#ifndef WEBRTC_SDP_H
#define WEBRTC_SDP_H

#include <cstdint>
#include <string>
#include <vector>

namespace Fluxer {

struct IceCandidate {
	std::string foundation;
	int component = 1;
	std::string transport;
	uint32_t priority = 0;
	std::string ip;
	int port = 0;
	std::string type;
};

struct SdpMedia {
	std::string kind;
	std::string mid;
	std::string proto;
	int port = 0;
	std::vector<int> payloadTypes;
	int opusPt = -1;
	int redPt = -1;
	int h264Pt = -1;
	int vp8Pt = -1;
	std::string opusFmtp;
	std::string direction;
};

struct SdpOffer {
	std::string iceUfrag;
	std::string icePwd;
	std::string fingerprint;
	std::string fingerprintAlgo = "sha-256";
	bool iceLite = false;
	std::vector<SdpMedia> media;
	std::vector<IceCandidate> candidates;
};

struct SdpAnswerParams {
	std::string iceUfrag;
	std::string icePwd;
	std::string fingerprint;
	uint64_t sessionId = 1;
	uint32_t audioSsrc = 0;
	uint32_t videoSsrc = 0;
	std::string audioCid = "mic";
	std::string setup;
	uint64_t sessionVersion = 2;
	int recvAudio = 4;
	int recvVideo = 4;
};

bool parseIceCandidate(const std::string &line, IceCandidate &out);
bool parseSdpOffer(const std::string &sdp, SdpOffer &out);
std::string formatSha256Fingerprint(const uint8_t hash[32]);
std::string buildSdpAnswer(const SdpOffer &offer, const SdpAnswerParams &local);
std::string buildSdpPublisherOffer(const SdpAnswerParams &local);
std::string randomIceToken(size_t len, uint64_t seed);

} // namespace Fluxer

#endif
