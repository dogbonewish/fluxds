#include "fluxer/webrtc_ice.h"
#include <cstring>
#include <vector>

namespace Fluxer {

static uint32_t rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

static void sha1(const uint8_t *data, size_t len, uint8_t out[20]) {
	uint32_t h[5] = {0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u};
	uint8_t block[64];
	size_t off = 0;
	auto process = [&](const uint8_t *b) {
		uint32_t w[80];
		for (int i = 0; i < 16; i++) {
			w[i] = (uint32_t(b[i * 4]) << 24) | (uint32_t(b[i * 4 + 1]) << 16) | (uint32_t(b[i * 4 + 2]) << 8) |
			       uint32_t(b[i * 4 + 3]);
		}
		for (int i = 16; i < 80; i++) {
			w[i] = rotr(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 31);
		}
		uint32_t a = h[0], c = h[1], d = h[2], e = h[3], f = h[4];
		for (int i = 0; i < 80; i++) {
			uint32_t t, k;
			if (i < 20) {
				t = (c & d) | ((~c) & e);
				k = 0x5A827999u;
			} else if (i < 40) {
				t = c ^ d ^ e;
				k = 0x6ED9EBA1u;
			} else if (i < 60) {
				t = (c & d) | (c & e) | (d & e);
				k = 0x8F1BBCDCu;
			} else {
				t = c ^ d ^ e;
				k = 0xCA62C1D6u;
			}
			t += rotr(a, 27) + f + k + w[i];
			f = e;
			e = d;
			d = rotr(c, 2);
			c = a;
			a = t;
		}
		h[0] += a;
		h[1] += c;
		h[2] += d;
		h[3] += e;
		h[4] += f;
	};

	while (off + 64 <= len) {
		process(data + off);
		off += 64;
	}
	size_t rem = len - off;
	std::memset(block, 0, 64);
	std::memcpy(block, data + off, rem);
	block[rem] = 0x80;
	const uint64_t bits = uint64_t(len) * 8;
	if (rem >= 56) {
		process(block);
		std::memset(block, 0, 64);
	}
	for (int i = 0; i < 8; i++) {
		block[63 - i] = uint8_t(bits >> (8 * i));
	}
	process(block);
	for (int i = 0; i < 5; i++) {
		out[i * 4] = uint8_t(h[i] >> 24);
		out[i * 4 + 1] = uint8_t(h[i] >> 16);
		out[i * 4 + 2] = uint8_t(h[i] >> 8);
		out[i * 4 + 3] = uint8_t(h[i]);
	}
}

static void hmacSha1(const uint8_t *key, size_t keyLen, const uint8_t *msg, size_t msgLen, uint8_t out[20]) {
	uint8_t k[64];
	std::memset(k, 0, 64);
	if (keyLen > 64) {
		sha1(key, keyLen, k);
	} else {
		std::memcpy(k, key, keyLen);
	}
	uint8_t ipad[64], opad[64];
	for (int i = 0; i < 64; i++) {
		ipad[i] = k[i] ^ 0x36;
		opad[i] = k[i] ^ 0x5c;
	}
	std::vector<uint8_t> inner(64 + msgLen);
	std::memcpy(inner.data(), ipad, 64);
	std::memcpy(inner.data() + 64, msg, msgLen);
	uint8_t ih[20];
	sha1(inner.data(), inner.size(), ih);
	uint8_t outer[84];
	std::memcpy(outer, opad, 64);
	std::memcpy(outer + 64, ih, 20);
	sha1(outer, 84, out);
}

static uint32_t crc32(const uint8_t *data, size_t len) {
	uint32_t c = 0xFFFFFFFFu;
	for (size_t i = 0; i < len; i++) {
		c ^= data[i];
		for (int b = 0; b < 8; b++) {
			c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
		}
	}
	return c ^ 0xFFFFFFFFu;
}

static void putU16(std::vector<uint8_t> &m, uint16_t v) {
	m.push_back(uint8_t(v >> 8));
	m.push_back(uint8_t(v));
}

static void putU32(std::vector<uint8_t> &m, uint32_t v) {
	m.push_back(uint8_t(v >> 24));
	m.push_back(uint8_t(v >> 16));
	m.push_back(uint8_t(v >> 8));
	m.push_back(uint8_t(v));
}

static uint16_t getU16(const uint8_t *p) { return uint16_t((p[0] << 8) | p[1]); }
static uint32_t getU32(const uint8_t *p) {
	return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
}

static void appendIntegrityAndFingerprint(std::vector<uint8_t> &msg, const std::string &pwd);

std::vector<uint8_t> buildStunBindingRequest(const std::string &localUfrag, const std::string &remoteUfrag,
                                             const std::string &remotePwd, const uint8_t txid[12]) {
	const std::string user = remoteUfrag + ":" + localUfrag;
	std::vector<uint8_t> msg;
	msg.reserve(128);
	putU16(msg, 0x0001);
	putU16(msg, 0);
	putU32(msg, 0x2112A442u);
	msg.insert(msg.end(), txid, txid + 12);

	putU16(msg, 0x0006);
	putU16(msg, uint16_t(user.size()));
	msg.insert(msg.end(), user.begin(), user.end());
	while (msg.size() % 4) {
		msg.push_back(0);
	}

	putU16(msg, 0x0024);
	putU16(msg, 4);
	putU32(msg, 2130706431u);

	putU16(msg, 0x8029);
	putU16(msg, 8);
	putU32(msg, 0);
	putU32(msg, 1);

	putU16(msg, 0x0025);
	putU16(msg, 0);

	appendIntegrityAndFingerprint(msg, remotePwd);
	return msg;
}

static void appendIntegrityAndFingerprint(std::vector<uint8_t> &msg, const std::string &pwd) {
	const size_t miOff = msg.size();
	putU16(msg, 0x0008);
	putU16(msg, 20);
	msg.resize(msg.size() + 20);
	const uint16_t lenWithMi = uint16_t(msg.size() - 20);
	msg[2] = uint8_t(lenWithMi >> 8);
	msg[3] = uint8_t(lenWithMi);
	uint8_t mi[20];
	hmacSha1(reinterpret_cast<const uint8_t *>(pwd.data()), pwd.size(), msg.data(), miOff, mi);
	std::memcpy(msg.data() + miOff + 4, mi, 20);

	const size_t fpOff = msg.size();
	putU16(msg, 0x8028);
	putU16(msg, 4);
	putU32(msg, 0);
	const uint16_t lenWithFp = uint16_t(msg.size() - 20);
	msg[2] = uint8_t(lenWithFp >> 8);
	msg[3] = uint8_t(lenWithFp);
	const uint32_t fp = crc32(msg.data(), fpOff) ^ 0x5354554Eu;
	msg[fpOff + 4] = uint8_t(fp >> 24);
	msg[fpOff + 5] = uint8_t(fp >> 16);
	msg[fpOff + 6] = uint8_t(fp >> 8);
	msg[fpOff + 7] = uint8_t(fp);
}

std::vector<uint8_t> buildStunBindingSuccess(const std::string &localPwd, const uint8_t txid[12], uint32_t ipHost,
                                             uint16_t portHost) {
	std::vector<uint8_t> msg;
	msg.reserve(64);
	putU16(msg, 0x0101);
	putU16(msg, 0);
	putU32(msg, 0x2112A442u);
	msg.insert(msg.end(), txid, txid + 12);
	putU16(msg, 0x0020);
	putU16(msg, 8);
	msg.push_back(0);
	msg.push_back(0x01);
	putU16(msg, uint16_t(portHost ^ 0x2112));
	putU32(msg, ipHost ^ 0x2112A442u);
	appendIntegrityAndFingerprint(msg, localPwd);
	return msg;
}

bool isStunBindingRequest(const uint8_t *data, size_t len) {
	return data && len >= 20 && getU16(data) == 0x0001 && getU32(data + 4) == 0x2112A442u;
}

bool parseStunBindingSuccess(const uint8_t *data, size_t len, const uint8_t txid[12], std::string &mappedIp,
                             int &mappedPort) {
	if (len < 20 || getU16(data) != 0x0101 || getU32(data + 4) != 0x2112A442u) {
		return false;
	}
	if (std::memcmp(data + 8, txid, 12) != 0) {
		return false;
	}
	const size_t declared = size_t(getU16(data + 2)) + 20;
	if (declared > len) {
		return false;
	}
	size_t off = 20;
	while (off + 4 <= declared) {
		const uint16_t atype = getU16(data + off);
		const uint16_t alen = getU16(data + off + 2);
		const uint8_t *v = data + off + 4;
		if (off + 4 + alen > declared) {
			return false;
		}
		if ((atype == 0x0020 || atype == 0x0001) && alen >= 8 && v[1] == 0x01) {
			uint16_t port = getU16(v + 2);
			uint32_t ip = getU32(v + 4);
			if (atype == 0x0020) {
				port ^= 0x2112;
				ip ^= 0x2112A442u;
			}
			char buf[16];
			unsigned o[4] = {(ip >> 24) & 255u, (ip >> 16) & 255u, (ip >> 8) & 255u, ip & 255u};
			int n = 0;
			for (int i = 0; i < 4; i++) {
				if (i) {
					buf[n++] = '.';
				}
				unsigned v = o[i];
				char tmp[3];
				int t = 0;
				do {
					tmp[t++] = char('0' + (v % 10));
					v /= 10;
				} while (v && t < 3);
				while (t--) {
					buf[n++] = tmp[t];
				}
			}
			buf[n] = 0;
			mappedIp = buf;
			mappedPort = port;
			return true;
		}
		off += 4 + ((alen + 3) & ~3);
	}
	return false;
}

bool parseStunErrorCode(const uint8_t *data, size_t len, int &code) {
	if (!data || len < 20 || getU16(data) != 0x0111 || getU32(data + 4) != 0x2112A442u) {
		return false;
	}
	const size_t declared = size_t(getU16(data + 2)) + 20;
	if (declared > len) {
		return false;
	}
	size_t off = 20;
	while (off + 4 <= declared) {
		const uint16_t atype = getU16(data + off);
		const uint16_t alen = getU16(data + off + 2);
		if (off + 4 + alen > declared) {
			return false;
		}
		if (atype == 0x0009 && alen >= 4) {
			code = int(data[off + 6]) * 100 + int(data[off + 7]);
			return code > 0;
		}
		off += 4 + ((alen + 3) & ~3);
	}
	return false;
}

std::vector<uint8_t> frameStunOverTcp(const std::vector<uint8_t> &stun) {
	std::vector<uint8_t> out;
	out.reserve(stun.size() + 2);
	putU16(out, uint16_t(stun.size()));
	out.insert(out.end(), stun.begin(), stun.end());
	return out;
}

bool webrtcCryptoSelfCheck() {
	uint8_t out[20];
	sha1(reinterpret_cast<const uint8_t *>("abc"), 3, out);
	const uint8_t expect[20] = {0xa9, 0x99, 0x3e, 0x36, 0x47, 0x06, 0x81, 0x6a, 0xba, 0x3e,
	                            0x25, 0x71, 0x78, 0x50, 0xc2, 0x6c, 0x9c, 0xd0, 0xd8, 0x9d};
	return std::memcmp(out, expect, 20) == 0;
}

} // namespace Fluxer
