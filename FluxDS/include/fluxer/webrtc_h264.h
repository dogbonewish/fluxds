#ifndef WEBRTC_H264_H
#define WEBRTC_H264_H

#include <cstdint>
#include <vector>

namespace Fluxer {

void splitAnnexB(const uint8_t *data, int len, std::vector<const uint8_t *> &nal, std::vector<int> &nalLen);

void packetizeH264(const uint8_t *nal, int nalLen, uint8_t pt, uint16_t &seq, uint32_t ts, uint32_t ssrc,
                   bool lastOfFrame, std::vector<std::vector<uint8_t>> &out);

void depacketizeH264(const uint8_t *pay, int len, bool marker, std::vector<uint8_t> &fu,
                     std::vector<std::vector<uint8_t>> &nals);

struct RemoteVideoTrack {
	uint32_t ssrc = 0;
	uint64_t lastMs = 0;
	bool haveFrame = false;
};

constexpr uint64_t kRemoteVideoGraceMs = 400;
constexpr uint64_t kRemoteVideoStaleMs = 1500;

bool acceptRemoteVideoSsrc(RemoteVideoTrack &track, uint32_t ssrc, uint64_t nowMs, bool &switched);

bool h264SpsDimensions(const uint8_t *nal, int len, int &width, int &height);

} // namespace Fluxer

#endif
