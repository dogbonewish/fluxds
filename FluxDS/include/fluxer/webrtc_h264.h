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

} // namespace Fluxer

#endif
