#include "fluxer/webrtc_sdp.h"
#include <cctype>
#include <cstdio>
#include <sstream>

namespace Fluxer {

static std::string trim(const std::string &s) {
	size_t a = 0;
	while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r')) {
		a++;
	}
	size_t b = s.size();
	while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r')) {
		b--;
	}
	return s.substr(a, b - a);
}

static bool startsWith(const std::string &s, const char *p) {
	return s.compare(0, std::char_traits<char>::length(p), p) == 0;
}

static const char *kOpusFmtp = "minptime=10;useinbandfec=1;usedtx=0;stereo=1;sprop-stereo=1";

static void appendRtpExtensions(std::ostringstream &o, bool audio) {
	o << "a=extmap:1 urn:ietf:params:rtp-hdrext:sdes:mid\r\n";
	if (audio) {
		o << "a=extmap:2 urn:ietf:params:rtp-hdrext:ssrc-audio-level\r\n";
	}
	o << "a=extmap:3 http://www.ietf.org/id/draft-holmer-rmcat-transport-wide-cc-extensions-01\r\n";
	o << "a=extmap:4 http://www.webrtc.org/experiments/rtp-hdrext/abs-send-time\r\n";
}

static void appendOpus(std::ostringstream &o, int opusPt, int redPt, const std::string &fmtp) {
	o << "a=rtpmap:" << opusPt << " opus/48000/2\r\n";
	o << "a=rtcp-fb:" << opusPt << " transport-cc\r\n";
	o << "a=fmtp:" << opusPt << ' ' << (fmtp.empty() ? kOpusFmtp : fmtp) << "\r\n";
	if (redPt >= 0) {
		o << "a=rtpmap:" << redPt << " red/48000/2\r\n";
		o << "a=fmtp:" << redPt << ' ' << opusPt << '/' << opusPt << "\r\n";
	}
}

bool parseIceCandidate(const std::string &line, IceCandidate &out) {
	std::string body = line;
	if (startsWith(body, "a=candidate:")) {
		body = body.substr(12);
	} else if (startsWith(body, "candidate:")) {
		body = body.substr(10);
	} else {
		return false;
	}

	std::istringstream in(body);
	IceCandidate c;
	if (!(in >> c.foundation >> c.component >> c.transport >> c.priority >> c.ip >> c.port)) {
		return false;
	}
	std::string typ;
	if (!(in >> typ) || typ != "typ" || !(in >> c.type)) {
		return false;
	}
	for (char &ch : c.transport) {
		ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
	}
	out = c;
	return !out.ip.empty() && out.port > 0;
}

bool parseSdpOffer(const std::string &sdp, SdpOffer &out) {
	out = SdpOffer();
	SdpMedia *media = nullptr;
	std::string line;
	size_t start = 0;
	while (start <= sdp.size()) {
		size_t end = sdp.find('\n', start);
		if (end == std::string::npos) {
			end = sdp.size();
		}
		line = trim(sdp.substr(start, end - start));
		start = end + 1;
		if (line.empty()) {
			if (end == sdp.size()) {
				break;
			}
			continue;
		}

		if (startsWith(line, "m=")) {
			out.media.push_back(SdpMedia());
			media = &out.media.back();
			std::istringstream in(line.substr(2));
			in >> media->kind >> media->port >> media->proto;
			int pt = 0;
			while (in >> pt) {
				media->payloadTypes.push_back(pt);
			}
			continue;
		}

		if (startsWith(line, "a=ice-lite")) {
			out.iceLite = true;
		} else if (startsWith(line, "a=ice-ufrag:")) {
			out.iceUfrag = line.substr(12);
		} else if (startsWith(line, "a=ice-pwd:")) {
			out.icePwd = line.substr(10);
		} else if (startsWith(line, "a=fingerprint:")) {
			const std::string rest = line.substr(14);
			const size_t sp = rest.find(' ');
			if (sp != std::string::npos) {
				out.fingerprintAlgo = rest.substr(0, sp);
				out.fingerprint = rest.substr(sp + 1);
			}
		} else if (startsWith(line, "a=candidate:")) {
			IceCandidate c;
			if (parseIceCandidate(line, c)) {
				out.candidates.push_back(c);
			}
		} else if (media) {
			if (startsWith(line, "a=mid:")) {
				media->mid = line.substr(6);
			} else if (line == "a=sendrecv" || line == "a=sendonly" || line == "a=recvonly" || line == "a=inactive") {
				media->direction = line.substr(2);
			} else if (startsWith(line, "a=rtpmap:")) {
				int pt = 0;
				char name[32] = {};
				if (std::sscanf(line.c_str(), "a=rtpmap:%d %31[^/]", &pt, name) == 2) {
					if (std::string(name) == "opus") {
						media->opusPt = pt;
					} else if (std::string(name) == "red") {
						media->redPt = pt;
					} else if (std::string(name) == "H264") {
						media->h264Pt = pt;
					} else if (std::string(name) == "VP8") {
						media->vp8Pt = pt;
					}
				}
			} else if (startsWith(line, "a=fmtp:") && media->opusPt >= 0) {
				const std::string prefix = "a=fmtp:" + std::to_string(media->opusPt);
				if (startsWith(line, prefix.c_str()) && line.size() > prefix.size() && line[prefix.size()] == ' ') {
					media->opusFmtp = line.substr(prefix.size() + 1);
				}
			}
		}

		if (end == sdp.size()) {
			break;
		}
	}

	return !out.iceUfrag.empty() && !out.icePwd.empty();
}

std::string formatSha256Fingerprint(const uint8_t hash[32]) {
	std::string out;
	out.reserve(32 * 3 - 1);
	for (int i = 0; i < 32; i++) {
		char buf[4];
		std::snprintf(buf, sizeof(buf), "%02X", hash[i]);
		if (i) {
			out += ':';
		}
		out += buf;
	}
	return out;
}

std::string randomIceToken(size_t len, uint64_t seed) {
	static const char kChars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
	std::string out;
	out.resize(len);
	uint64_t x = seed ? seed : 1;
	for (size_t i = 0; i < len; i++) {
		x = x * 6364136223846793005ULL + 1;
		out[i] = kChars[(x >> 33) % (sizeof(kChars) - 1)];
	}
	return out;
}

std::string buildSdpAnswer(const SdpOffer &offer, const SdpAnswerParams &local) {
	if (local.iceUfrag.empty() || local.icePwd.empty() || local.fingerprint.empty()) {
		return {};
	}

	std::string group;
	for (const auto &m : offer.media) {
		if (!m.mid.empty()) {
			if (!group.empty()) {
				group += ' ';
			}
			group += m.mid;
		}
	}

	std::ostringstream o;
	o << "v=0\r\n";
	o << "o=- " << local.sessionId << ' ' << (local.sessionVersion ? local.sessionVersion : 2) << " IN IP4 0.0.0.0\r\n";
	o << "s=-\r\n";
	o << "t=0 0\r\n";
	if (!group.empty()) {
		o << "a=group:BUNDLE " << group << "\r\n";
	}
	o << "a=fingerprint:sha-256 " << local.fingerprint << "\r\n";
	o << "a=extmap-allow-mixed\r\n";
	o << "a=ice-options:trickle\r\n";
	o << "a=ice-ufrag:" << local.iceUfrag << "\r\n";
	o << "a=ice-pwd:" << local.icePwd << "\r\n";
	o << "a=setup:" << (local.setup.empty() ? "active" : local.setup) << "\r\n";

	for (const auto &m : offer.media) {
		if (m.kind == "audio") {
			const int pt = m.opusPt >= 0 ? m.opusPt : (m.payloadTypes.empty() ? 111 : m.payloadTypes[0]);
			const int red = m.redPt;
			o << "m=audio 9 UDP/TLS/RTP/SAVPF " << pt;
			if (red >= 0) {
				o << ' ' << red;
			}
			o << "\r\n";
			o << "c=IN IP4 0.0.0.0\r\n";
			o << "a=rtcp-mux\r\n";
			if (!m.mid.empty()) {
				o << "a=mid:" << m.mid << "\r\n";
			}
			std::string dir = "recvonly";
			if (m.direction == "recvonly") {
				dir = "sendonly";
			} else if (m.direction == "sendrecv") {
				dir = "sendrecv";
			} else if (m.direction == "inactive") {
				dir = "inactive";
			}
			o << "a=" << dir << "\r\n";
			appendRtpExtensions(o, true);
			appendOpus(o, pt, red, m.opusFmtp.empty() ? kOpusFmtp : m.opusFmtp);
			if ((dir == "sendonly" || dir == "sendrecv") && local.audioSsrc) {
				const std::string cid = local.audioCid.empty() ? "mic" : local.audioCid;
				o << "a=ssrc:" << local.audioSsrc << " cname:fluxds\r\n";
				o << "a=ssrc:" << local.audioSsrc << " msid:fluxds " << cid << "\r\n";
			}
		} else if (m.kind == "application") {
			o << "m=application 9 UDP/DTLS/SCTP webrtc-datachannel\r\n";
			o << "c=IN IP4 0.0.0.0\r\n";
			if (!m.mid.empty()) {
				o << "a=mid:" << m.mid << "\r\n";
			}
			o << "a=sctp-port:5000\r\n";
			o << "a=inactive\r\n";
		} else if (m.kind == "video") {
			const int pt = m.h264Pt >= 0 ? m.h264Pt : (m.payloadTypes.empty() ? 102 : m.payloadTypes[0]);
			o << "m=video 9 UDP/TLS/RTP/SAVPF " << pt << "\r\n";
			o << "c=IN IP4 0.0.0.0\r\n";
			o << "a=rtcp-mux\r\n";
			if (!m.mid.empty()) {
				o << "a=mid:" << m.mid << "\r\n";
			}
			std::string dir = "recvonly";
			if (m.direction == "recvonly") {
				dir = "sendonly";
			} else if (m.direction == "sendrecv") {
				dir = "sendrecv";
			} else if (m.direction == "inactive") {
				dir = "inactive";
			}
			o << "a=" << dir << "\r\n";
			appendRtpExtensions(o, false);
			o << "a=rtpmap:" << pt << " H264/90000\r\n";
			if ((dir == "sendonly" || dir == "sendrecv") && local.videoSsrc) {
				o << "a=ssrc:" << local.videoSsrc << " cname:fluxds\r\n";
				o << "a=ssrc:" << local.videoSsrc << " msid:fluxds camera\r\n";
			}
			o << "a=fmtp:" << pt << " level-asymmetry-allowed=1;packetization-mode=1;profile-level-id=42e01e\r\n";
			o << "a=rtcp-fb:" << pt << " nack\r\n";
			o << "a=rtcp-fb:" << pt << " nack pli\r\n";
		} else {
			o << "m=" << m.kind << " 0 " << (m.proto.empty() ? "UDP/TLS/RTP/SAVPF" : m.proto) << " 0\r\n";
			if (!m.mid.empty()) {
				o << "a=mid:" << m.mid << "\r\n";
			}
			o << "a=inactive\r\n";
		}
	}

	return o.str();
}

std::string buildSdpPublisherOffer(const SdpAnswerParams &local) {
	if (local.iceUfrag.empty() || local.icePwd.empty() || local.fingerprint.empty()) {
		return {};
	}

	std::ostringstream o;
	o << "v=0\r\n";
	o << "o=- " << local.sessionId << ' ' << (local.sessionVersion ? local.sessionVersion : 2)
	  << " IN IP4 0.0.0.0\r\n";
	o << "s=-\r\n";
	o << "t=0 0\r\n";
	const int recvN = local.recvAudio > 0 ? local.recvAudio : 4;
	const int recvV = local.recvVideo > 0 ? local.recvVideo : 2;
	const int videoMid = 2 + recvN;
	o << "a=group:BUNDLE 0 1";
	for (int i = 0; i < recvN; i++) {
		o << ' ' << (2 + i);
	}
	o << ' ' << videoMid;
	for (int i = 0; i < recvV; i++) {
		o << ' ' << (videoMid + 1 + i);
	}
	o << "\r\n";
	o << "a=msid-semantic: WMS *\r\n";
	o << "a=fingerprint:sha-256 " << local.fingerprint << "\r\n";
	o << "a=extmap-allow-mixed\r\n";
	o << "a=ice-options:trickle\r\n";
	o << "a=ice-ufrag:" << local.iceUfrag << "\r\n";
	o << "a=ice-pwd:" << local.icePwd << "\r\n";
	o << "a=setup:" << (local.setup.empty() ? "actpass" : local.setup) << "\r\n";
	o << "m=audio 9 UDP/TLS/RTP/SAVPF 111\r\n";
	o << "c=IN IP4 0.0.0.0\r\n";
	o << "a=rtcp-mux\r\n";
	o << "a=mid:0\r\n";
	o << "a=sendrecv\r\n";
	appendRtpExtensions(o, true);
	appendOpus(o, 111, -1, kOpusFmtp);
	if (local.audioSsrc) {
		const std::string cid = local.audioCid.empty() ? "mic" : local.audioCid;
		o << "a=ssrc:" << local.audioSsrc << " cname:fluxds\r\n";
		o << "a=ssrc:" << local.audioSsrc << " msid:fluxds " << cid << "\r\n";
		o << "a=msid:fluxds " << cid << "\r\n";
	}
	o << "m=application 9 UDP/DTLS/SCTP webrtc-datachannel\r\n";
	o << "c=IN IP4 0.0.0.0\r\n";
	o << "a=mid:1\r\n";
	o << "a=sctp-port:5000\r\n";
	for (int i = 0; i < recvN; i++) {
		o << "m=audio 9 UDP/TLS/RTP/SAVPF 63 111\r\n";
		o << "c=IN IP4 0.0.0.0\r\n";
		o << "a=rtcp-mux\r\n";
		o << "a=mid:" << (2 + i) << "\r\n";
		o << "a=recvonly\r\n";
		appendRtpExtensions(o, true);
		appendOpus(o, 111, 63, kOpusFmtp);
	}
	o << "m=video 9 UDP/TLS/RTP/SAVPF 102\r\n";
	o << "c=IN IP4 0.0.0.0\r\n";
	o << "a=rtcp-mux\r\n";
	o << "a=mid:" << videoMid << "\r\n";
	o << "a=sendonly\r\n";
	appendRtpExtensions(o, false);
	o << "a=rtpmap:102 H264/90000\r\n";
	o << "a=fmtp:102 level-asymmetry-allowed=1;packetization-mode=1;profile-level-id=42e01e\r\n";
	o << "a=rtcp-fb:102 nack\r\n";
	o << "a=rtcp-fb:102 nack pli\r\n";
	if (local.videoSsrc) {
		o << "a=ssrc:" << local.videoSsrc << " cname:fluxds\r\n";
		o << "a=ssrc:" << local.videoSsrc << " msid:fluxds camera\r\n";
		o << "a=msid:fluxds camera\r\n";
	}
	for (int i = 0; i < recvV; i++) {
		o << "m=video 9 UDP/TLS/RTP/SAVPF 102 96\r\n";
		o << "c=IN IP4 0.0.0.0\r\n";
		o << "a=rtcp-mux\r\n";
		o << "a=mid:" << (videoMid + 1 + i) << "\r\n";
		o << "a=recvonly\r\n";
		appendRtpExtensions(o, false);
		o << "a=rtpmap:102 H264/90000\r\n";
		o << "a=fmtp:102 level-asymmetry-allowed=1;packetization-mode=1;profile-level-id=42e01e\r\n";
		o << "a=rtcp-fb:102 nack\r\n";
		o << "a=rtcp-fb:102 nack pli\r\n";
		o << "a=rtpmap:96 VP8/90000\r\n";
		o << "a=rtcp-fb:96 nack\r\n";
		o << "a=rtcp-fb:96 nack pli\r\n";
	}
	return o.str();
}

} // namespace Fluxer
