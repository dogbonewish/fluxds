#ifndef LIVEKIT_SIGNAL_H
#define LIVEKIT_SIGNAL_H

#include "fluxer/webrtc_audio.h"
#include "fluxer/webrtc_video.h"
#include "fluxer/webrtc_dtls.h"
#include "fluxer/webrtc_sdp.h"
#include "fluxer/webrtc_srtp.h"
#include "network/websocket_client.h"
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace Fluxer {

class LiveKitSignal {
  public:
	enum class State {
		Idle,
		Connecting,
		Open,
		Joined,
		Answered,
		IceChecking,
		IceConnected,
		DtlsConnected,
		Hearing,
		Failed
	};

	void requestConnect(const std::string &endpoint, const std::string &token);
	void requestDisconnect();
	void abort();
	void closeNow();
	void poll();

	State getState() const;
	void setCameraEnabled(bool on) { cam.setWanted(on); }
	void setCameraInner(bool inner) { cam.setInner(inner); }
	bool cameraEnabled() const { return cam.wanted(); }
	bool cameraInner() const { return cam.inner(); }
	bool copyPreview(uint8_t *rgb565, int max, int &w, int &h) { return cam.copyPreview(rgb565, max, w, h); }
	bool copyRemote(uint8_t *rgb565, int max, int &w, int &h) { return vidRx.copyFrame(rgb565, max, w, h); }
	bool remoteVideo() const { return vidRx.hasFrame(); }

  private:
	struct IceLink {
		WebrtcDtls dtls;
		WebrtcSrtp srtp;
		WebrtcSrtp srtpAlt;
		WebrtcSrtp srtpTx;
		std::string localUfrag;
		std::string localPwd;
		std::string remoteUfrag;
		std::string remotePwd;
		std::string mid;
		std::vector<IceCandidate> remotes;
		sockaddr_in peer{};
		int fd = -1;
		int port = 0;
		int ticks = 0;
		int rx = 0;
		int rtp = 0;
		int target = 0;
		bool checkLogged = false;
		bool mappedLogged = false;
		bool havePeer = false;
		uint8_t stunTxid[12]{};
	};

	void handleSignal(std::string &msg);
	void handleJoin(const std::string &frame);
	void handleOffer(const std::string &frame);
	void handleAnswer(const std::string &frame);
	void handleTrickle(const std::string &frame);
	void subscribeTracks(const std::string &frame);
	void startIce(IceLink &link, const SdpOffer &offer, int target, bool forceMux);
	void stopLink(IceLink &link);
	void stopIce();
	void sendIceChecks(IceLink &link);
	void recvIce(IceLink &link);
	void addRemote(IceLink &link, const IceCandidate &c, bool forceMux);
	void trickleHost(const std::string &ip, int port, const std::string &mid, int target);
	void tryStartIceTcp();
	void pollIceTcp();
	void markIceUp(IceLink &link, const char *how, const std::string &ip, int port);
	void handleRtp(IceLink &link, const uint8_t *data, size_t len);
	void armSrtp(IceLink &link);
	void sendMic();
	void sendCam();
	void maybePublishCamera();
	void ensureRecvAudio(int n);
	void ensureRecvMedia(int aud, int vid);
	void sendPublisherOffer(uint32_t id);
	IceLink &linkForTarget(int target);

	Network::WebSocketClient ws;
	mutable std::mutex mutex;
	std::string pendingUrl;
	std::string connectNext;
	bool wantDisconnect = false;
	bool closing = false;
	State state = State::Idle;

	IceLink pub;
	IceLink sub;
	VoiceRx audio;
	VoiceTx mic;
	VoiceCam cam;
	VoiceVideoRx vidRx;
	uint32_t pubSsrc = 0;
	uint32_t vidSsrc = 0;
	uint16_t rtpSeq = 0;
	uint16_t vidSeq = 0;
	uint32_t rtpTs = 0;
	uint32_t vidTs = 0;
	bool rtpMarked = false;
	bool cameraAnnounced = false;
	int txLog = 0;
	int camLog = 0;
	int opusPt = 111;
	int redPt = -1;
	int h264Pt = 102;
	int recvAudio = 4;
	int recvVideo = 4;
	int vp8Pt = 96;
	uint32_t sdpId = 1;
	uint64_t sdpSession = 0;
	uint64_t sdpVersion = 2;
	uint64_t renegotiateAt = 0;
	int offersSent = 0;
	std::vector<std::string> localSids;
	int tcpFd = -1;
	bool tcpConnecting = false;
	bool tcpSent = false;
	std::vector<uint8_t> tcpRx;
	uint8_t tcpTxid[12] = {};
};

} // namespace Fluxer

#endif
