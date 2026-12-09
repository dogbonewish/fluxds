#include "fluxer/livekit_signal.h"
#include "fluxer/protocol.h"
#include "fluxer/webrtc_h264.h"
#include "fluxer/webrtc_ice.h"
#include "log.h"
#include <3ds.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <vector>

namespace Fluxer {

void LiveKitSignal::requestConnect(const std::string &endpoint, const std::string &token) {
	if (!pub.dtls.ensureCert()) {
		std::lock_guard<std::mutex> lock(mutex);
		state = State::Failed;
		return;
	}
	const uint64_t seed = osGetTime();
	pub.localUfrag = randomIceToken(8, seed);
	pub.localPwd = randomIceToken(24, seed ^ 0x9e3779b97f4a7c15ULL);
	SdpAnswerParams local;
	local.iceUfrag = pub.localUfrag;
	local.icePwd = pub.localPwd;
	local.fingerprint = pub.dtls.fingerprint();
	local.sessionId = seed;
	pubSsrc = uint32_t(seed) | 1u;
	vidSsrc = uint32_t(seed ^ 0x9e3779b9u) | 1u;
	if (vidSsrc == pubSsrc) {
		vidSsrc ^= 2u;
	}
	local.audioSsrc = pubSsrc;
	local.videoSsrc = vidSsrc;
	local.audioCid = "mic";
	rtpSeq = uint16_t(seed);
	vidSeq = uint16_t(seed >> 8);
	rtpTs = 0;
	vidTs = 0;
	rtpMarked = false;
	txLog = 0;
	camLog = 0;
	h264Pt = 102;
	vp8Pt = 96;
	sdpId = 1;
	sdpSession = seed;
	sdpVersion = 2;
	renegotiateAt = 0;
	offersSent = 0;
	localSids.clear();
	recvAudio = 4;
	recvVideo = 4;
	local.recvAudio = recvAudio;
	local.recvVideo = recvVideo;
	sub.target = 1;
	const std::string offer = buildSdpPublisherOffer(local);
	const std::string url = buildLiveKitRtcUrl(endpoint, token, offer);
	std::lock_guard<std::mutex> lock(mutex);
	pendingUrl = url;
	wantDisconnect = false;
	state = url.empty() ? State::Failed : State::Connecting;
}

void LiveKitSignal::requestDisconnect() {
	std::lock_guard<std::mutex> lock(mutex);
	pendingUrl.clear();
	wantDisconnect = true;
}

void LiveKitSignal::abort() {
	ws.abort();
	requestDisconnect();
}

void LiveKitSignal::closeNow() {
	closing = true;
	ws.abort();
	ws.disconnect();
	stopIce();
	connectNext.clear();
	closing = false;
	std::lock_guard<std::mutex> lock(mutex);
	pendingUrl.clear();
	wantDisconnect = false;
	state = State::Idle;
}

LiveKitSignal::State LiveKitSignal::getState() const {
	std::lock_guard<std::mutex> lock(mutex);
	return state;
}

void LiveKitSignal::stopLink(IceLink &link) {
	if (link.fd >= 0) {
		close(link.fd);
		link.fd = -1;
	}
	link.port = 0;
	link.ticks = 0;
	link.checkLogged = false;
	link.havePeer = false;
	link.mappedLogged = false;
	link.dtls.stop();
	link.srtp.reset();
	link.srtpAlt.reset();
	link.srtpTx.reset();
	link.remotes.clear();
	link.remoteUfrag.clear();
	link.remotePwd.clear();
	link.mid.clear();
}

void LiveKitSignal::stopIce() {
	cam.stop();
	vidRx.stop();
	cameraAnnounced = false;
	Logger::vfpSanitize();
	stopLink(pub);
	stopLink(sub);
	audio.stop();
	mic.stop();
	if (tcpFd >= 0) {
		close(tcpFd);
		tcpFd = -1;
	}
	tcpConnecting = false;
	tcpSent = false;
	tcpRx.clear();
}

void LiveKitSignal::addRemote(IceLink &link, const IceCandidate &c, bool forceMux) {
	auto push = [&](IceCandidate x) {
		if (x.ip.empty() || x.port <= 0) {
			return;
		}
		for (char &ch : x.transport) {
			ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
		}
		if (x.transport.empty()) {
			x.transport = "udp";
		}
		for (const auto &e : link.remotes) {
			if (e.ip == x.ip && e.port == x.port && e.transport == x.transport) {
				return;
			}
		}
		link.remotes.push_back(x);
	};
	push(c);
	if (forceMux && c.ip.find(':') == std::string::npos) {
		IceCandidate mux = c;
		mux.transport = "udp";
		mux.port = 7881;
		push(mux);
		IceCandidate tcp = c;
		tcp.transport = "tcp";
		tcp.port = 7881;
		push(tcp);
	}
}

void LiveKitSignal::trickleHost(const std::string &ip, int port, const std::string &mid, int target) {
	char cand[160];
	Logger::format(cand, sizeof(cand), "candidate:1 1 udp 2130706431 %s %d typ host", ip.c_str(), port);
	const std::string frame = buildLiveKitTrickleFrame(cand, mid.empty() ? "0" : mid, 0, target);
	ws.sendBinary(std::vector<uint8_t>(frame.begin(), frame.end()));
	Logger::log("[Voice] trickle %s:%d t=%d", ip.c_str(), port, target);
}

void LiveKitSignal::sendIceChecks(IceLink &link) {
	if (link.fd < 0 || link.localUfrag.empty() || link.remotePwd.empty()) {
		return;
	}
	const auto req = buildStunBindingRequest(link.localUfrag, link.remoteUfrag, link.remotePwd, link.stunTxid);
	int sent = 0;
	for (const auto &c : link.remotes) {
		if (c.transport != "udp" || c.ip.find(':') != std::string::npos) {
			continue;
		}
		sockaddr_in dest;
		std::memset(&dest, 0, sizeof(dest));
		dest.sin_family = AF_INET;
		dest.sin_port = htons(uint16_t(c.port));
		if (inet_aton(c.ip.c_str(), &dest.sin_addr) == 0) {
			continue;
		}
		const int n = sendto(link.fd, req.data(), req.size(), 0, reinterpret_cast<sockaddr *>(&dest), sizeof(dest));
		if (n < 0) {
			Logger::log("[Voice] ice send %s:%d fail %d", c.ip.c_str(), c.port, errno);
			continue;
		}
		if (!link.checkLogged) {
			Logger::log("[Voice] ice check t=%d %s:%d n=%d", link.target, c.ip.c_str(), c.port, n);
		}
		sent++;
	}
	if (sent == 0) {
		Logger::log("[Voice] ice check none t=%d remotes=%u", link.target, (unsigned)link.remotes.size());
	} else {
		link.checkLogged = true;
	}
}

void LiveKitSignal::armSrtp(IceLink &link) {
	if (link.srtp.ready()) {
		return;
	}
	DtlsSrtpKeys keys;
	if (!link.dtls.exportSrtp(keys)) {
		return;
	}
	if (!link.srtp.install(keys.clientKey, keys.clientSalt, keys.tagLen)) {
		Logger::log("[Voice] srtp install failed t=%d", link.target);
		return;
	}
	link.srtpAlt.install(keys.serverKey, keys.serverSalt, keys.tagLen);
	link.srtpTx.install(keys.serverKey, keys.serverSalt, keys.tagLen);
	audio.start();
	if (link.target == 0) {
		mic.start();
		if (cam.wanted()) {
			cam.start();
		}
	}
	Logger::log("[Voice] srtp ready t=%d tag=%d", link.target, keys.tagLen);
}

void LiveKitSignal::sendMic() {
	if (!mic.sending() || pub.fd < 0 || !pub.srtpTx.ready() || pubSsrc == 0) {
		return;
	}
	if (!pub.havePeer) {
		for (const auto &c : pub.remotes) {
			if (c.transport != "udp" || c.ip.find(':') != std::string::npos) {
				continue;
			}
			std::memset(&pub.peer, 0, sizeof(pub.peer));
			pub.peer.sin_family = AF_INET;
			pub.peer.sin_port = htons(uint16_t(c.port));
			if (inet_aton(c.ip.c_str(), &pub.peer.sin_addr) != 0) {
				pub.havePeer = true;
				break;
			}
		}
		if (!pub.havePeer) {
			return;
		}
	}
	uint8_t opus[400];
	const int n = mic.pullOpus(opus, int(sizeof(opus)));
	if (n <= 0) {
		return;
	}
	const int pt = opusPt > 0 && opusPt != 63 ? opusPt : 111;
	std::vector<uint8_t> pkt(12 + size_t(n));
	pkt[0] = 0x80;
	pkt[1] = uint8_t(pt);
	if (!rtpMarked) {
		pkt[1] |= 0x80;
		rtpMarked = true;
	}
	pkt[2] = uint8_t(rtpSeq >> 8);
	pkt[3] = uint8_t(rtpSeq);
	pkt[4] = uint8_t(rtpTs >> 24);
	pkt[5] = uint8_t(rtpTs >> 16);
	pkt[6] = uint8_t(rtpTs >> 8);
	pkt[7] = uint8_t(rtpTs);
	pkt[8] = uint8_t(pubSsrc >> 24);
	pkt[9] = uint8_t(pubSsrc >> 16);
	pkt[10] = uint8_t(pubSsrc >> 8);
	pkt[11] = uint8_t(pubSsrc);
	std::memcpy(pkt.data() + 12, opus, size_t(n));
	rtpSeq++;
	rtpTs += 960;
	if (!pub.srtpTx.protect(pkt)) {
		return;
	}
	sendto(pub.fd, pkt.data(), pkt.size(), 0, reinterpret_cast<sockaddr *>(&pub.peer), sizeof(pub.peer));
	if (txLog < 3) {
		txLog++;
		Logger::log("[Voice] tx opus %d srtp %u seq=%u", n, (unsigned)pkt.size(), (unsigned)(rtpSeq - 1));
	}
}

void LiveKitSignal::maybePublishCamera() {
	if (cameraAnnounced || !cam.wanted() || vidSsrc == 0 || !ws.isConnected()) {
		return;
	}
	const State st = getState();
	if (st == State::Idle || st == State::Connecting || st == State::Open || st == State::Failed) {
		return;
	}
	const std::string camAdd = buildLiveKitAddCameraTrackFrame(vidSsrc);
	if (camAdd.empty() || !ws.sendBinary(std::vector<uint8_t>(camAdd.begin(), camAdd.end()))) {
		return;
	}
	cameraAnnounced = true;
	Logger::log("[Voice] publish camera");
}

void LiveKitSignal::sendCam() {
	maybePublishCamera();
	cam.apply();
	if (!cam.sending() || pub.fd < 0 || !pub.srtpTx.ready() || vidSsrc == 0 || !pub.havePeer) {
		return;
	}
	uint8_t annex[8000];
	const int n = cam.pullAnnexB(annex, int(sizeof(annex)));
	if (n <= 0) {
		return;
	}
	std::vector<const uint8_t *> nals;
	std::vector<int> nalLens;
	splitAnnexB(annex, n, nals, nalLens);
	if (nals.empty()) {
		return;
	}
	const int pt = h264Pt > 0 ? h264Pt : 102;
	std::vector<std::vector<uint8_t>> pkts;
	for (size_t i = 0; i < nals.size(); i++) {
		packetizeH264(nals[i], nalLens[i], uint8_t(pt), vidSeq, vidTs, vidSsrc, i + 1 == nals.size(), pkts);
	}
	int sent = 0;
	for (auto &pkt : pkts) {
		if (!pub.srtpTx.protect(pkt)) {
			continue;
		}
		sendto(pub.fd, pkt.data(), pkt.size(), 0, reinterpret_cast<sockaddr *>(&pub.peer), sizeof(pub.peer));
		sent++;
	}
	vidTs += 18000;
	if (camLog < 3) {
		camLog++;
		Logger::log("[Voice] tx cam nals=%d pkts=%d bytes=%d seq=%u", (int)nals.size(), sent, n, (unsigned)(vidSeq - 1));
	}
}

static bool unwrapRed(const uint8_t *&pay, size_t &payLen, int &pt) {
	if (payLen == 0) {
		return false;
	}
	size_t off = 0;
	while (off < payLen && (pay[off] & 0x80)) {
		if (off + 4 > payLen) {
			return false;
		}
		const int block = ((pay[off + 2] & 0x03) << 8) | pay[off + 3];
		off += 4 + size_t(block);
	}
	if (off >= payLen) {
		return false;
	}
	pt = pay[off] & 0x7f;
	off += 1;
	pay += off;
	payLen -= off;
	return true;
}

void LiveKitSignal::handleRtp(IceLink &link, const uint8_t *data, size_t len) {
	armSrtp(link);
	if (!link.srtp.ready() || len < 12) {
		return;
	}
	const int wirePt = data[1] & 0x7f;
	if ((unsigned)data[1] >= 200 || (wirePt >= 72 && wirePt <= 76)) {
		return;
	}
	std::vector<uint8_t> pkt(data, data + len);
	WebrtcSrtp *use = &link.srtp;
	if (!use->unprotect(pkt)) {
		pkt.assign(data, data + len);
		if (!link.srtpAlt.ready() || !link.srtpAlt.unprotect(pkt)) {
			if (link.srtp.lastAuthFail() == 1 || link.srtp.lastAuthFail() == 20) {
				Logger::log("[Voice] srtp fail t=%d n=%d pt=%d %02x%02x", link.target, (int)len, wirePt,
				            (unsigned)data[0], (unsigned)data[1]);
			}
			return;
		}
		use = &link.srtpAlt;
		if (link.srtp.lastAuthFail() <= 2) {
			Logger::log("[Voice] srtp using server-write keys");
		}
	}
	if (pkt.size() < 12) {
		return;
	}
	int pt = pkt[1] & 0x7f;
	int hdr = 12 + 4 * (pkt[0] & 0x0f);
	if (pkt[0] & 0x10) {
		if (pkt.size() < size_t(hdr + 4)) {
			return;
		}
		hdr += 4 + 4 * ((pkt[hdr + 2] << 8) | pkt[hdr + 3]);
	}
	if (hdr < 12 || pkt.size() <= size_t(hdr)) {
		return;
	}
	size_t end = pkt.size();
	if ((pkt[0] & 0x20) != 0) {
		const size_t pad = pkt[end - 1];
		if (pad == 0 || pad > end - size_t(hdr)) {
			return;
		}
		end -= pad;
	}
	const uint8_t *pay = pkt.data() + hdr;
	size_t payLen = end - size_t(hdr);
	const uint32_t ssrc = (uint32_t(pkt[8]) << 24) | (uint32_t(pkt[9]) << 16) | (uint32_t(pkt[10]) << 8) | pkt[11];
	const bool marker = (pkt[1] & 0x80) != 0;
	if (pt == h264Pt || pt == 102) {
		if (ssrc != vidSsrc) {
			vidRx.pushRtp(ssrc, pay, int(payLen), marker);
			link.rtp++;
		}
		return;
	}
	if (pt == vp8Pt || pt == 96) {
		static int vp8log = 0;
		if (vp8log < 4) {
			vp8log++;
			Logger::log("[Voice] vp8 pt=%d ssrc=%u n=%u (h264 only)", pt, (unsigned)ssrc, (unsigned)payLen);
		}
		link.rtp++;
		return;
	}
	if (pt != opusPt && pt != 111 && pt != 63 && (redPt < 0 || pt != redPt)) {
		static int skipLog = 0;
		if (skipLog < 6) {
			skipLog++;
			Logger::log("[Voice] rtp skip t=%d pt=%d n=%u", link.target, pt, (unsigned)pkt.size());
		}
		return;
	}
	if ((redPt >= 0 && pt == redPt) || pt == 63) {
		unwrapRed(pay, payLen, pt);
	}
	static int rtpLog = 0;
	if (rtpLog < 3) {
		rtpLog++;
		Logger::log("[Voice] rtp t=%d pt=%d n=%u pay=%u", link.target, pt, (unsigned)pkt.size(), (unsigned)payLen);
	}
	audio.pushOpus(ssrc, pay, payLen);
	link.rtp++;
	if (audio.hearing()) {
		std::lock_guard<std::mutex> lock(mutex);
		state = State::Hearing;
	}
	(void)use;
}

void LiveKitSignal::recvIce(IceLink &link) {
	if (link.fd < 0) {
		return;
	}
	for (int i = 0; i < 24; i++) {
		uint8_t buf[1500];
		sockaddr_in from;
		socklen_t fromLen = sizeof(from);
		const int n = recvfrom(link.fd, buf, sizeof(buf), 0, reinterpret_cast<sockaddr *>(&from), &fromLen);
		if (n <= 0) {
			return;
		}
		link.rx++;
		if (n >= 2 && buf[0] >= 20 && buf[0] <= 63) {
			link.peer = from;
			link.havePeer = true;
			link.dtls.start(link.fd, from);
			link.dtls.push(buf, size_t(n), from);
			if (link.dtls.connected()) {
				armSrtp(link);
				std::lock_guard<std::mutex> lock(mutex);
				if (state != State::Hearing) {
					state = State::DtlsConnected;
				}
			}
			continue;
		}
		if (n >= 12 && (buf[0] & 0xC0) == 0x80) {
			handleRtp(link, buf, size_t(n));
			continue;
		}
		if (isStunBindingRequest(buf, size_t(n))) {
			link.peer = from;
			link.havePeer = true;
			uint8_t txid[12];
			std::memcpy(txid, buf + 8, 12);
			const auto resp =
			    buildStunBindingSuccess(link.localPwd, txid, ntohl(from.sin_addr.s_addr), ntohs(from.sin_port));
			sendto(link.fd, resp.data(), resp.size(), 0, reinterpret_cast<sockaddr *>(&from), fromLen);
			if (!link.mappedLogged) {
				Logger::log("[Voice] ice stun reply t=%d %s:%d", link.target, inet_ntoa(from.sin_addr),
				            (int)ntohs(from.sin_port));
			}
			continue;
		}
		int errCode = 0;
		if (parseStunErrorCode(buf, size_t(n), errCode)) {
			Logger::log("[Voice] ice stun err %d t=%d from %s:%d", errCode, link.target, inet_ntoa(from.sin_addr),
			            (int)ntohs(from.sin_port));
			continue;
		}
		std::string mappedIp;
		int mappedPort = 0;
		if (parseStunBindingSuccess(buf, size_t(n), link.stunTxid, mappedIp, mappedPort)) {
			markIceUp(link, "udp", mappedIp, mappedPort);
			continue;
		}
		Logger::log("[Voice] ice rx t=%d %d from %s:%d %02x%02x", link.target, n, inet_ntoa(from.sin_addr),
		            (int)ntohs(from.sin_port), n > 0 ? (unsigned)buf[0] : 0, n > 1 ? (unsigned)buf[1] : 0);
	}
}

void LiveKitSignal::markIceUp(IceLink &link, const char *how, const std::string &ip, int port) {
	if (!link.mappedLogged) {
		Logger::log("[Voice] ice mapped t=%d %s %s:%d", link.target, how, ip.c_str(), port);
		link.mappedLogged = true;
	}
	if (link.havePeer && link.fd >= 0) {
		link.dtls.start(link.fd, link.peer);
	}
	std::lock_guard<std::mutex> lock(mutex);
	if (state != State::DtlsConnected && state != State::Hearing) {
		state = State::IceConnected;
	}
}

LiveKitSignal::IceLink &LiveKitSignal::linkForTarget(int target) { return target == 1 ? sub : pub; }

void LiveKitSignal::tryStartIceTcp() {
	if (tcpFd >= 0 || pub.remotePwd.empty() || pub.localUfrag.empty()) {
		return;
	}
	{
		std::lock_guard<std::mutex> lock(mutex);
		if (state == State::IceConnected || state == State::DtlsConnected || state == State::Hearing) {
			return;
		}
	}
	const IceCandidate *pick = nullptr;
	for (const auto &c : pub.remotes) {
		if (c.transport != "tcp" || c.ip.find(':') != std::string::npos || c.port <= 0) {
			continue;
		}
		if (!pick || c.port == 7881) {
			pick = &c;
		}
	}
	if (!pick) {
		return;
	}

	tcpFd = socket(AF_INET, SOCK_STREAM, 0);
	if (tcpFd < 0) {
		Logger::log("[Voice] ice tcp socket failed %d", errno);
		return;
	}
	fcntl(tcpFd, F_SETFL, O_NONBLOCK);
	sockaddr_in dest;
	std::memset(&dest, 0, sizeof(dest));
	dest.sin_family = AF_INET;
	dest.sin_port = htons(uint16_t(pick->port));
	if (inet_aton(pick->ip.c_str(), &dest.sin_addr) == 0) {
		close(tcpFd);
		tcpFd = -1;
		return;
	}
	const int rc = connect(tcpFd, reinterpret_cast<sockaddr *>(&dest), sizeof(dest));
	if (rc == 0) {
		tcpConnecting = false;
	} else if (errno == EINPROGRESS || errno == EWOULDBLOCK || errno == EAGAIN) {
		tcpConnecting = true;
	} else {
		Logger::log("[Voice] ice tcp connect %s:%d fail %d", pick->ip.c_str(), pick->port, errno);
		close(tcpFd);
		tcpFd = -1;
		return;
	}
	tcpSent = false;
	tcpRx.clear();
	const uint64_t t = osGetTime();
	for (int i = 0; i < 12; i++) {
		tcpTxid[i] = uint8_t((t >> ((i + 3) % 8)) ^ (uint64_t(i) * 31));
	}
	Logger::log("[Voice] ice tcp %s:%d", pick->ip.c_str(), pick->port);
}

void LiveKitSignal::pollIceTcp() {
	if (tcpFd < 0) {
		return;
	}

	if (tcpConnecting) {
		int err = 0;
		socklen_t elen = sizeof(err);
		if (getsockopt(tcpFd, SOL_SOCKET, SO_ERROR, &err, &elen) != 0) {
			Logger::log("[Voice] ice tcp so_error %d", errno);
			close(tcpFd);
			tcpFd = -1;
			tcpConnecting = false;
			return;
		}
		if (err == EINPROGRESS || err == EWOULDBLOCK || err == EAGAIN) {
			return;
		}
		if (err != 0) {
			Logger::log("[Voice] ice tcp so_error %d", err);
			close(tcpFd);
			tcpFd = -1;
			tcpConnecting = false;
			return;
		}
		tcpConnecting = false;
		Logger::log("[Voice] ice tcp connected");
	}

	if (!tcpSent && !pub.remotePwd.empty()) {
		const auto req = buildStunBindingRequest(pub.localUfrag, pub.remoteUfrag, pub.remotePwd, tcpTxid);
		const auto framed = frameStunOverTcp(req);
		const int n = send(tcpFd, framed.data(), framed.size(), 0);
		if (n == int(framed.size())) {
			tcpSent = true;
			Logger::log("[Voice] ice tcp stun %d", n);
		} else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINPROGRESS || errno == ENOTCONN)) {
			return;
		} else if (n < 0) {
			Logger::log("[Voice] ice tcp send fail %d", errno);
			close(tcpFd);
			tcpFd = -1;
			return;
		}
	}

	uint8_t buf[512];
	const int n = recv(tcpFd, buf, sizeof(buf), 0);
	if (n < 0) {
		if (errno != EAGAIN && errno != EWOULDBLOCK) {
			Logger::log("[Voice] ice tcp recv fail %d", errno);
			close(tcpFd);
			tcpFd = -1;
		}
		return;
	}
	if (n == 0) {
		Logger::log("[Voice] ice tcp closed");
		close(tcpFd);
		tcpFd = -1;
		return;
	}
	tcpRx.insert(tcpRx.end(), buf, buf + n);
	Logger::log("[Voice] ice tcp rx %d tot=%u %02x%02x", n, (unsigned)tcpRx.size(), (unsigned)tcpRx[0],
	            tcpRx.size() > 1 ? (unsigned)tcpRx[1] : 0);

	auto consume = [this](const uint8_t *data, size_t len) {
		int errCode = 0;
		if (parseStunErrorCode(data, len, errCode)) {
			Logger::log("[Voice] ice tcp stun err %d", errCode);
			return;
		}
		std::string mappedIp;
		int mappedPort = 0;
		if (parseStunBindingSuccess(data, len, tcpTxid, mappedIp, mappedPort)) {
			markIceUp(pub, "tcp", mappedIp, mappedPort);
		}
	};

	if (tcpRx.size() >= 20 && tcpRx[0] == 0x01 && (tcpRx[1] == 0x01 || tcpRx[1] == 0x11)) {
		consume(tcpRx.data(), tcpRx.size());
		tcpRx.clear();
		return;
	}
	while (tcpRx.size() >= 2) {
		const uint16_t body = uint16_t((tcpRx[0] << 8) | tcpRx[1]);
		if (body == 0 || body > 2048) {
			Logger::log("[Voice] ice tcp frame %u", (unsigned)body);
			tcpRx.clear();
			return;
		}
		if (tcpRx.size() < size_t(2 + body)) {
			return;
		}
		consume(tcpRx.data() + 2, body);
		tcpRx.erase(tcpRx.begin(), tcpRx.begin() + 2 + body);
	}
}

void LiveKitSignal::startIce(IceLink &link, const SdpOffer &offer, int target, bool forceMux) {
	if (link.fd >= 0) {
		close(link.fd);
		link.fd = -1;
	}
	link.target = target;
	link.rx = 0;
	link.rtp = 0;
	link.remoteUfrag = offer.iceUfrag;
	link.remotePwd = offer.icePwd;
	link.remotes.clear();
	link.checkLogged = false;
	link.mappedLogged = false;
	link.havePeer = false;
	link.srtp.reset();
	link.srtpAlt.reset();
	link.srtpTx.reset();
	for (const auto &c : offer.candidates) {
		addRemote(link, c, forceMux);
	}
	link.fd = socket(AF_INET, SOCK_DGRAM, 0);
	if (link.fd < 0) {
		Logger::log("[Voice] ice socket failed t=%d %d", target, errno);
		return;
	}
	int reuse = 1;
	setsockopt(link.fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
	link.port = 0;
	int bindErr = 0;
	for (int i = 0; i < 16 && link.port == 0; i++) {
		sockaddr_in addr;
		std::memset(&addr, 0, sizeof(addr));
		addr.sin_family = AF_INET;
		addr.sin_addr.s_addr = htonl(INADDR_ANY);
		addr.sin_port = htons(uint16_t(49152 + ((osGetTime() + uint64_t(i) * 17 + uint64_t(target) * 97) % 16000)));
		if (bind(link.fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) == 0) {
			socklen_t alen = sizeof(addr);
			if (getsockname(link.fd, reinterpret_cast<sockaddr *>(&addr), &alen) == 0) {
				link.port = ntohs(addr.sin_port);
			} else {
				link.port = ntohs(addr.sin_port);
			}
		} else {
			bindErr = errno;
		}
	}
	if (link.port <= 0) {
		Logger::log("[Voice] ice bind failed t=%d %d", target, bindErr);
		close(link.fd);
		link.fd = -1;
		return;
	}
	Logger::log("[Voice] ice bound t=%d %d ufrag=%u rpwd=%u", target, link.port, (unsigned)link.localUfrag.size(),
	            (unsigned)link.remotePwd.size());
	fcntl(link.fd, F_SETFL, O_NONBLOCK);
	const uint64_t t = osGetTime();
	for (int i = 0; i < 12; i++) {
		link.stunTxid[i] = uint8_t((t >> (i % 8)) ^ (uint64_t(i) * 17) ^ uint8_t(target * 13));
	}

	in_addr ip{}, mask{}, bcast{};
	if (SOCU_GetIPInfo(&ip, &mask, &bcast) == 0 && ip.s_addr && link.port > 0) {
		const char *s = inet_ntoa(ip);
		if (s) {
			trickleHost(s, link.port, link.mid.empty() ? (target ? "0" : pub.mid) : link.mid, target);
		}
	}

	{
		std::lock_guard<std::mutex> lock(mutex);
		if (state != State::DtlsConnected && state != State::Hearing) {
			state = State::IceChecking;
		}
	}
	if (target == 0) {
		tryStartIceTcp();
	}
	sendIceChecks(link);
}

void LiveKitSignal::subscribeTracks(const std::string &frame) {
	std::vector<std::string> sids;
	if (extractLiveKitTrackSids(frame, sids) <= 0) {
		return;
	}
	std::vector<std::string> remote;
	for (const auto &sid : sids) {
		bool mine = false;
		for (const auto &own : localSids) {
			if (own == sid) {
				mine = true;
				break;
			}
		}
		if (!mine) {
			remote.push_back(sid);
		}
	}
	if (remote.empty()) {
		return;
	}
	const std::string payload = buildLiveKitSubscribeFrame(remote);
	if (payload.empty() || !ws.sendBinary(std::vector<uint8_t>(payload.begin(), payload.end()))) {
		Logger::log("[Voice] subscribe send failed");
		return;
	}
	const std::string settings = buildLiveKitTrackSettingsFrame(remote);
	if (!settings.empty()) {
		ws.sendBinary(std::vector<uint8_t>(settings.begin(), settings.end()));
	}
	Logger::log("[Voice] subscribe %d tracks", (int)remote.size());
	renegotiateAt = osGetTime() + 500;
}

void LiveKitSignal::handleJoin(const std::string &frame) {
	{
		std::lock_guard<std::mutex> lock(mutex);
		state = State::Joined;
	}
	Logger::log("[Voice] livekit join");
	subscribeTracks(frame);
	const std::string add = buildLiveKitAddTrackFrame("mic");
	if (!add.empty()) {
		ws.sendBinary(std::vector<uint8_t>(add.begin(), add.end()));
		Logger::log("[Voice] publish mic");
	}
	maybePublishCamera();
}

void LiveKitSignal::handleAnswer(const std::string &frame) {
	std::string type;
	std::string sdp;
	uint32_t id = 0;
	if (!extractLiveKitSessionDescription(frame, type, sdp, id) || sdp.empty()) {
		Logger::log("[Voice] answer missing sdp");
		return;
	}
	SdpOffer remote;
	if (!parseSdpOffer(sdp, remote)) {
		Logger::log("[Voice] answer sdp parse failed");
		return;
	}
	for (const auto &m : remote.media) {
		if (m.kind == "audio") {
			if (m.opusPt >= 0) {
				opusPt = m.opusPt;
			}
			if (m.redPt >= 0) {
				redPt = m.redPt;
			}
		} else if (m.kind == "video") {
			if (m.h264Pt >= 0) {
				h264Pt = m.h264Pt;
			}
			if (m.vp8Pt >= 0) {
				vp8Pt = m.vp8Pt;
			}
		}
	}
	int audioSend = 0;
	int audioOther = 0;
	int audioDead = 0;
	int ssrcs = 0;
	for (size_t at = 0; (at = sdp.find("a=ssrc:", at)) != std::string::npos; at += 7) {
		ssrcs++;
	}
	for (const auto &m : remote.media) {
		if (m.kind != "audio") {
			continue;
		}
		if (m.port == 0) {
			audioDead++;
		} else if (m.direction == "sendonly" || m.direction == "sendrecv") {
			audioSend++;
		} else {
			audioOther++;
		}
	}
	Logger::log("[Voice] answer recv (%u bytes) opus=%d red=%d h264=%d vp8=%d ice=%d audioSend=%d audioOther=%d dead=%d ssrc=%d",
	            (unsigned)sdp.size(), opusPt, redPt, h264Pt, vp8Pt, pub.fd, audioSend, audioOther, audioDead, ssrcs);
	if (pub.fd < 0) {
		startIce(pub, remote, 0, true);
	} else {
		if (!remote.iceUfrag.empty()) {
			pub.remoteUfrag = remote.iceUfrag;
		}
		if (!remote.icePwd.empty()) {
			pub.remotePwd = remote.icePwd;
		}
		for (const auto &c : remote.candidates) {
			addRemote(pub, c, true);
		}
		if (!remote.candidates.empty()) {
			sendIceChecks(pub);
		}
	}
}

void LiveKitSignal::handleTrickle(const std::string &frame) {
	std::string raw;
	int target = 0;
	if (!extractLiveKitTrickle(frame, raw, target)) {
		return;
	}
	std::string line = raw;
	const size_t pos = raw.find("candidate:");
	if (pos != std::string::npos) {
		line = raw.substr(pos);
		const size_t end = line.find('"');
		if (end != std::string::npos) {
			line = line.substr(0, end);
		}
	}
	IceCandidate c;
	if (!parseIceCandidate(line, c)) {
		return;
	}
	IceLink &link = linkForTarget(target);
	addRemote(link, c, target == 0);
	Logger::log("[Voice] trickle in t=%d %s:%d %s", target, c.ip.c_str(), c.port, c.transport.c_str());
	link.checkLogged = false;
	if (target == 0) {
		tryStartIceTcp();
	}
	sendIceChecks(link);
}

void LiveKitSignal::handleOffer(const std::string &frame) {
	std::string type;
	std::string sdp;
	uint32_t id = 0;
	if (!extractLiveKitSessionDescription(frame, type, sdp, id) || sdp.empty()) {
		Logger::log("[Voice] offer missing sdp");
		return;
	}

	SdpOffer offer;
	if (!parseSdpOffer(sdp, offer)) {
		Logger::log("[Voice] offer sdp parse failed");
		return;
	}

	const bool onPublisher = pub.fd >= 0;
	if (!onPublisher && (sub.localUfrag.empty() || sub.localPwd.empty())) {
		const uint64_t seed = osGetTime() ^ 0x9e3779b97f4a7c15ULL;
		sub.localUfrag = randomIceToken(8, seed);
		sub.localPwd = randomIceToken(24, seed ^ 0x7f4a7c159e3779b9ULL);
	}
	WebrtcDtls &cert = onPublisher ? pub.dtls : sub.dtls;
	if (!cert.ensureCert()) {
		Logger::log("[Voice] dtls cert failed");
		return;
	}
	SdpAnswerParams local;
	local.iceUfrag = onPublisher ? pub.localUfrag : sub.localUfrag;
	local.icePwd = onPublisher ? pub.localPwd : sub.localPwd;
	local.fingerprint = cert.fingerprint();
	local.sessionId = sdpSession ? sdpSession : osGetTime();
	local.sessionVersion = ++sdpVersion;
	if (onPublisher) {
		local.setup = pub.dtls.connected() ? "passive" : "active";
		local.audioSsrc = pubSsrc;
		local.videoSsrc = vidSsrc;
	}
	sub.mid.clear();
	for (const auto &m : offer.media) {
		if (m.kind == "audio") {
			if (sub.mid.empty() && !m.mid.empty()) {
				sub.mid = m.mid;
			}
			if (m.opusPt >= 0) {
				opusPt = m.opusPt;
			}
			if (m.redPt >= 0) {
				redPt = m.redPt;
			}
		} else if (m.kind == "video") {
			if (m.h264Pt >= 0) {
				h264Pt = m.h264Pt;
			}
			if (m.vp8Pt >= 0) {
				vp8Pt = m.vp8Pt;
			}
		}
	}

	const std::string answer = buildSdpAnswer(offer, local);
	if (answer.empty()) {
		Logger::log("[Voice] answer build failed");
		return;
	}
	const std::string payload = buildLiveKitAnswerFrame(answer, id);
	if (!ws.sendBinary(std::vector<uint8_t>(payload.begin(), payload.end()))) {
		Logger::log("[Voice] answer send failed");
		return;
	}
	Logger::log("[Voice] %s answer sent (%u bytes, opus=%d)", onPublisher ? "pub" : "sub", (unsigned)answer.size(),
	            opusPt);
	if (onPublisher) {
		if (!offer.iceUfrag.empty()) {
			pub.remoteUfrag = offer.iceUfrag;
		}
		if (!offer.icePwd.empty()) {
			pub.remotePwd = offer.icePwd;
		}
		for (const auto &c : offer.candidates) {
			addRemote(pub, c, true);
		}
		sendIceChecks(pub);
		return;
	}
	{
		std::lock_guard<std::mutex> lock(mutex);
		if (state != State::DtlsConnected && state != State::Hearing) {
			state = State::Answered;
		}
	}
	startIce(sub, offer, 1, false);
}

void LiveKitSignal::handleSignal(std::string &msg) {
	const LiveKitSignalKind kind = peekLiveKitSignal(msg);
	if (kind == LiveKitSignalKind::Ping) {
		return;
	}
	if (kind == LiveKitSignalKind::Join) {
		handleJoin(msg);
		return;
	}
	if (kind == LiveKitSignalKind::Offer) {
		handleOffer(msg);
		return;
	}
	if (kind == LiveKitSignalKind::Answer) {
		handleAnswer(msg);
		return;
	}
	if (kind == LiveKitSignalKind::Trickle) {
		handleTrickle(msg);
		return;
	}
	if (kind == LiveKitSignalKind::Update) {
		subscribeTracks(msg);
		return;
	}

	int numAudios = 0;
	int numVideos = 0;
	if (extractLiveKitMediaSections(msg, numAudios, numVideos)) {
		Logger::log("[Voice] need media audio=%d video=%d have=%d/%d", numAudios, numVideos, recvAudio, recvVideo);
		if (numAudios > recvAudio) {
			recvAudio = numAudios;
		}
		if (numVideos > recvVideo) {
			recvVideo = numVideos;
		}
		renegotiateAt = osGetTime() + (pub.srtp.ready() ? 200 : 0);
		return;
	}

	if (!msg.empty()) {
		const uint8_t *p = reinterpret_cast<const uint8_t *>(msg.data());
		const uint8_t *end = p + msg.size();
		uint64_t tag = 0;
		if (msg.size() >= 1) {
			tag = uint64_t(msg[0]);
			if ((msg[0] & 0x80) == 0 && (tag >> 3) == 6) {
				std::string sid;
				if (extractLiveKitPublishedSid(msg, sid)) {
					bool seen = false;
					for (const auto &own : localSids) {
						if (own == sid) {
							seen = true;
							break;
						}
					}
					if (!seen) {
						localSids.push_back(sid);
					}
					Logger::log("[Voice] track published %s", sid.c_str());
				} else {
					Logger::log("[Voice] track published");
				}
				return;
			}
		}
		(void)p;
		(void)end;
	}
	if (kind == LiveKitSignalKind::Leave) {
		int reason = 0;
		int action = 0;
		extractLiveKitLeave(msg, reason, action);
		Logger::log("[Voice] livekit leave reason=%d action=%d", reason, action);
		std::lock_guard<std::mutex> lock(mutex);
		pendingUrl.clear();
		wantDisconnect = true;
		state = State::Failed;
		return;
	}
	if (!msg.empty() && msg.find("v=0") != std::string::npos) {
		std::string type;
		std::string sdp;
		uint32_t id = 0;
		if (extractLiveKitSessionDescription(msg, type, sdp, id) && !sdp.empty()) {
			if (type == "offer") {
				handleOffer(msg);
			} else if (type == "answer") {
				handleAnswer(msg);
			}
			return;
		}
	}
	std::lock_guard<std::mutex> lock(mutex);
	std::string subSid;
	int subErr = -1;
	if (extractLiveKitSubscriptionResult(msg, subSid, subErr)) {
		static int subLogs = 0;
		if (subLogs < 6) {
			subLogs++;
			Logger::log("[Voice] subscribe result %s err=%d", subSid.c_str(), subErr);
		}
		if (pub.rtp == 0 && offersSent < 4 && renegotiateAt == 0) {
			renegotiateAt = osGetTime() + 250;
		}
		return;
	}
	if (!msg.empty() && msg[0] == '{') {
		Logger::log("[Voice] livekit json %.*s", (int)msg.size(), msg.c_str());
	} else {
		const unsigned b0 = msg.empty() ? 0 : (unsigned)(unsigned char)msg[0];
		const unsigned b1 = msg.size() < 2 ? 0 : (unsigned)(unsigned char)msg[1];
		Logger::log("[Voice] livekit other 0x%02x 0x%02x (%u bytes)", b0, b1, (unsigned)msg.size());
	}
}

void LiveKitSignal::sendPublisherOffer(uint32_t id) {
	if (pub.localUfrag.empty() || pub.localPwd.empty()) {
		return;
	}
	SdpAnswerParams local;
	local.iceUfrag = pub.localUfrag;
	local.icePwd = pub.localPwd;
	local.fingerprint = pub.dtls.fingerprint();
	local.sessionId = sdpSession ? sdpSession : osGetTime();
	local.sessionVersion = ++sdpVersion;
	if (pub.dtls.connected()) {
		local.setup = "passive";
	}
	local.audioSsrc = pubSsrc;
	local.videoSsrc = vidSsrc;
	local.audioCid = "mic";
	local.recvAudio = recvAudio;
	local.recvVideo = recvVideo;
	const std::string offer = buildSdpPublisherOffer(local);
	if (offer.empty()) {
		return;
	}
	const std::string frame = buildLiveKitOfferFrame(offer, id);
	ws.sendBinary(std::vector<uint8_t>(frame.begin(), frame.end()));
	Logger::log("[Voice] publisher offer recv=%d/%d id=%u", recvAudio, recvVideo, (unsigned)id);
}

void LiveKitSignal::ensureRecvAudio(int n) { ensureRecvMedia(n, recvVideo); }

void LiveKitSignal::ensureRecvMedia(int aud, int vid) {
	bool more = false;
	if (aud > recvAudio) {
		recvAudio = aud;
		more = true;
	}
	if (vid > recvVideo) {
		recvVideo = vid;
		more = true;
	}
	if (!more && sdpId > 1) {
		return;
	}
	sendPublisherOffer(++sdpId);
}

void LiveKitSignal::poll() {
	Logger::vfpSanitize();
	std::string url;
	bool drop = false;
	{
		std::lock_guard<std::mutex> lock(mutex);
		if (wantDisconnect) {
			wantDisconnect = false;
			drop = true;
			pendingUrl.clear();
		} else if (!pendingUrl.empty()) {
			url = pendingUrl;
			pendingUrl.clear();
		}
	}

	if (drop) {
		closing = true;
		cam.stop();
		Logger::vfpSanitize();
		if (ws.getState() != Network::WebSocketState::DISCONNECTED &&
		    ws.getState() != Network::WebSocketState::CLOSED) {
			ws.abort();
			ws.disconnect();
		}
		stopIce();
		connectNext.clear();
		closing = false;
		Logger::vfpSanitize();
		std::lock_guard<std::mutex> lock(mutex);
		state = State::Idle;
		return;
	}

	if (!url.empty()) {
		closing = true;
		cam.stop();
		Logger::vfpSanitize();
		if (ws.getState() != Network::WebSocketState::DISCONNECTED &&
		    ws.getState() != Network::WebSocketState::CLOSED) {
			ws.abort();
			ws.disconnect();
		}
		stopIce();
		closing = false;
		Logger::vfpSanitize();
		connectNext = url;
		return;
	}

	if (!connectNext.empty()) {
		url = connectNext;
		connectNext.clear();
		ws.setOnMessage([this](std::string &msg) { handleSignal(msg); });
		ws.setOnError([this](const std::string &err) {
			Logger::log("[Voice] livekit error: %s", err.c_str());
			std::lock_guard<std::mutex> lock(mutex);
			state = State::Failed;
		});
		ws.setOnClose([this](int code, const std::string &reason) {
			Logger::log("[Voice] livekit closed: %d %s", code, reason.c_str());
			if (closing) {
				return;
			}
			std::lock_guard<std::mutex> lock(mutex);
			if (state != State::Idle) {
				state = State::Failed;
			}
		});

		Logger::vfpSanitize();
		Logger::log("[Voice] livekit connecting");
		if (!ws.connect(url)) {
			std::lock_guard<std::mutex> lock(mutex);
			state = State::Failed;
			return;
		}
		std::lock_guard<std::mutex> lock(mutex);
		if (state == State::Connecting) {
			state = State::Open;
		}
	}

	if (ws.isConnected()) {
		ws.poll();
		maybePublishCamera();
	}
	recvIce(pub);
	recvIce(sub);
	pollIceTcp();
	pub.dtls.poll();
	sub.dtls.poll();
	if (pub.dtls.connected()) {
		armSrtp(pub);
		if (pub.srtp.ready() && renegotiateAt && osGetTime() >= renegotiateAt && offersSent < 6) {
			renegotiateAt = 0;
			offersSent++;
			sendPublisherOffer(++sdpId);
		}
		sendMic();
		sendCam();
	}
	if (sub.dtls.connected()) {
		armSrtp(sub);
	}
	{
		std::lock_guard<std::mutex> lock(mutex);
		if (audio.hearing()) {
			state = State::Hearing;
		} else if ((pub.dtls.connected() || sub.dtls.connected()) && state != State::Hearing) {
			state = State::DtlsConnected;
		}
	}
	if (pub.fd >= 0 || sub.fd >= 0 || tcpFd >= 0) {
		pub.ticks++;
		sub.ticks++;
		if (pub.ticks % 100 == 0) {
			sendIceChecks(pub);
			sendIceChecks(sub);
			if (pub.dtls.connected() && !audio.hearing()) {
				Logger::log("[Voice] waiting rtp opus=%d red=%d rx=%d/%d rtp=%d/%d mic=%d tx=%d", opusPt, redPt, pub.rx,
				            sub.rx, pub.rtp, sub.rtp, mic.queued(), txLog);
			}
		}
	}
}

} // namespace Fluxer
