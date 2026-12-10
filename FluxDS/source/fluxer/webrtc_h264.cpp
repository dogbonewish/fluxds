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

static int readBit(const uint8_t *p, int len, int &bit) {
	if (bit / 8 >= len) {
		return 0;
	}
	const int v = (p[bit / 8] >> (7 - (bit & 7))) & 1;
	bit++;
	return v;
}

static int readUe(const uint8_t *p, int len, int &bit) {
	int z = 0;
	while (readBit(p, len, bit) == 0) {
		z++;
		if (z > 31) {
			return 0;
		}
	}
	int v = 0;
	for (int i = 0; i < z; i++) {
		v = (v << 1) | readBit(p, len, bit);
	}
	return ((1 << z) - 1) + v;
}

bool h264SpsDimensions(const uint8_t *nal, int len, int &width, int &height) {
	if (!nal || len < 5 || (nal[0] & 0x1f) != 7) {
		return false;
	}
	int bit = 32;
	const int profile = nal[1];
	readUe(nal, len, bit);
	int chroma = 1;
	if (profile == 100 || profile == 110 || profile == 122 || profile == 244 || profile == 44 || profile == 83 ||
	    profile == 86 || profile == 118 || profile == 128 || profile == 138) {
		chroma = readUe(nal, len, bit);
		if (chroma == 3) {
			readBit(nal, len, bit);
		}
		readUe(nal, len, bit);
		readUe(nal, len, bit);
		readBit(nal, len, bit);
		if (readBit(nal, len, bit)) {
			return false;
		}
	}
	readUe(nal, len, bit);
	const int poc = readUe(nal, len, bit);
	if (poc == 0) {
		readUe(nal, len, bit);
	} else if (poc == 1) {
		readBit(nal, len, bit);
		readUe(nal, len, bit);
		readUe(nal, len, bit);
		const int n = readUe(nal, len, bit);
		for (int i = 0; i < n; i++) {
			readUe(nal, len, bit);
		}
	}
	readUe(nal, len, bit);
	readBit(nal, len, bit);
	const int picW = readUe(nal, len, bit) + 1;
	const int picH = readUe(nal, len, bit) + 1;
	const int frameMbsOnly = readBit(nal, len, bit);
	if (!frameMbsOnly) {
		readBit(nal, len, bit);
	}
	readBit(nal, len, bit);
	int cropL = 0;
	int cropR = 0;
	int cropT = 0;
	int cropB = 0;
	if (readBit(nal, len, bit)) {
		cropL = readUe(nal, len, bit);
		cropR = readUe(nal, len, bit);
		cropT = readUe(nal, len, bit);
		cropB = readUe(nal, len, bit);
	}
	int subW = 1;
	int subH = 1;
	if (chroma == 1) {
		subW = 2;
		subH = 2;
	} else if (chroma == 2) {
		subW = 2;
		subH = 1;
	}
	const int unitX = subW;
	const int unitY = subH * (2 - frameMbsOnly);
	width = picW * 16 - (cropL + cropR) * unitX;
	height = picH * 16 * (2 - frameMbsOnly) - (cropT + cropB) * unitY;
	if (width < 16 || height < 16 || width > 1920 || height > 1088) {
		return false;
	}
	return true;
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
