#include "fluxer/webrtc_h264.h"
#include <cstring>

namespace Fluxer {

static const int kChunk = 1100;

static int nalType(const uint8_t *nal, int len) {
	if (!nal || len < 1) {
		return -1;
	}
	return nal[0] & 0x1f;
}

void splitAnnexB(const uint8_t *data, int len, std::vector<const uint8_t *> &nal, std::vector<int> &nalLen) {
	nal.clear();
	nalLen.clear();
	if (!data || len < 3) {
		return;
	}
	int i = 0;
	auto start = [&](int p) {
		if (p + 3 <= len && data[p] == 0 && data[p + 1] == 0 && data[p + 2] == 1) {
			return 3;
		}
		if (p + 4 <= len && data[p] == 0 && data[p + 1] == 0 && data[p + 2] == 0 && data[p + 3] == 1) {
			return 4;
		}
		return 0;
	};
	int sc = start(0);
	if (!sc) {
		nal.push_back(data);
		nalLen.push_back(len);
		return;
	}
	i = sc;
	while (i < len) {
		int j = i;
		while (j < len && !start(j)) {
			j++;
		}
		if (j > i) {
			nal.push_back(data + i);
			nalLen.push_back(j - i);
		}
		if (j >= len) {
			break;
		}
		i = j + start(j);
	}
}

static void rtpHdr(std::vector<uint8_t> &pkt, uint8_t pt, uint16_t seq, uint32_t ts, uint32_t ssrc, bool marker) {
	pkt[0] = 0x80;
	pkt[1] = uint8_t(pt & 0x7f);
	if (marker) {
		pkt[1] |= 0x80;
	}
	pkt[2] = uint8_t(seq >> 8);
	pkt[3] = uint8_t(seq);
	pkt[4] = uint8_t(ts >> 24);
	pkt[5] = uint8_t(ts >> 16);
	pkt[6] = uint8_t(ts >> 8);
	pkt[7] = uint8_t(ts);
	pkt[8] = uint8_t(ssrc >> 24);
	pkt[9] = uint8_t(ssrc >> 16);
	pkt[10] = uint8_t(ssrc >> 8);
	pkt[11] = uint8_t(ssrc);
}

void packetizeH264(const uint8_t *nal, int nalLen, uint8_t pt, uint16_t &seq, uint32_t ts, uint32_t ssrc,
                   bool lastOfFrame, std::vector<std::vector<uint8_t>> &out) {
	if (!nal || nalLen < 1) {
		return;
	}
	const int t = nalType(nal, nalLen);
	if (t == 9 || t == 12) {
		return;
	}
	if (nalLen <= kChunk) {
		std::vector<uint8_t> pkt(12 + size_t(nalLen));
		rtpHdr(pkt, pt, seq++, ts, ssrc, lastOfFrame);
		std::memcpy(pkt.data() + 12, nal, size_t(nalLen));
		out.push_back(std::move(pkt));
		return;
	}
	const uint8_t nri = uint8_t(nal[0] & 0x60);
	const uint8_t typ = uint8_t(nal[0] & 0x1f);
	int off = 1;
	bool first = true;
	while (off < nalLen) {
		const int take = nalLen - off < kChunk - 2 ? nalLen - off : kChunk - 2;
		const bool lastFrag = off + take >= nalLen;
		std::vector<uint8_t> pkt(14 + size_t(take));
		rtpHdr(pkt, pt, seq++, ts, ssrc, lastFrag && lastOfFrame);
		pkt[12] = uint8_t(nri | 28);
		pkt[13] = typ;
		if (first) {
			pkt[13] |= 0x80;
		}
		if (lastFrag) {
			pkt[13] |= 0x40;
		}
		std::memcpy(pkt.data() + 14, nal + off, size_t(take));
		out.push_back(std::move(pkt));
		off += take;
		first = false;
	}
}

void depacketizeH264(const uint8_t *pay, int len, bool marker, std::vector<uint8_t> &fu,
                     std::vector<std::vector<uint8_t>> &nals) {
	if (!pay || len < 1) {
		return;
	}
	const int t = pay[0] & 0x1f;
	if (t >= 1 && t <= 23) {
		fu.clear();
		nals.emplace_back(pay, pay + len);
		return;
	}
	if (t == 24) {
		fu.clear();
		int off = 1;
		while (off + 2 <= len) {
			const int n = (int(pay[off]) << 8) | pay[off + 1];
			off += 2;
			if (n <= 0 || off + n > len) {
				break;
			}
			nals.emplace_back(pay + off, pay + off + n);
			off += n;
		}
		return;
	}
	if (t != 28 || len < 2) {
		return;
	}
	const uint8_t fuHdr = pay[1];
	const bool start = (fuHdr & 0x80) != 0;
	const bool end = (fuHdr & 0x40) != 0;
	if (start) {
		fu.clear();
		fu.push_back(uint8_t((pay[0] & 0x60) | (fuHdr & 0x1f)));
	} else if (fu.empty()) {
		return;
	}
	fu.insert(fu.end(), pay + 2, pay + len);
	if (end || marker) {
		nals.push_back(fu);
		fu.clear();
	}
}

bool acceptRemoteVideoSsrc(RemoteVideoTrack &track, uint32_t ssrc, uint64_t nowMs, bool &switched) {
	switched = false;
	if (ssrc == 0) {
		return false;
	}
	if (track.ssrc == 0) {
		track.ssrc = ssrc;
		track.lastMs = nowMs;
		track.haveFrame = false;
		return true;
	}
	if (ssrc == track.ssrc) {
		track.lastMs = nowMs;
		return true;
	}
	const uint64_t silent = nowMs >= track.lastMs ? nowMs - track.lastMs : 0;
	const uint64_t limit = track.haveFrame ? kRemoteVideoStaleMs : kRemoteVideoGraceMs;
	if (silent < limit) {
		return false;
	}
	switched = true;
	track.ssrc = ssrc;
	track.lastMs = nowMs;
	track.haveFrame = false;
	return true;
}

} // namespace Fluxer
