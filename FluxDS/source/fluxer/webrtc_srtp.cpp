#include "fluxer/webrtc_srtp.h"
#include <cstring>

namespace Fluxer {

static const uint8_t sbox[256] = {
    0x63, 0x7c, 0x77, 0x7b, 0xf2, 0x6b, 0x6f, 0xc5, 0x30, 0x01, 0x67, 0x2b, 0xfe, 0xd7, 0xab, 0x76, 0xca, 0x82, 0xc9,
    0x7d, 0xfa, 0x59, 0x47, 0xf0, 0xad, 0xd4, 0xa2, 0xaf, 0x9c, 0xa4, 0x72, 0xc0, 0xb7, 0xfd, 0x93, 0x26, 0x36, 0x3f,
    0xf7, 0xcc, 0x34, 0xa5, 0xe5, 0xf1, 0x71, 0xd8, 0x31, 0x15, 0x04, 0xc7, 0x23, 0xc3, 0x18, 0x96, 0x05, 0x9a, 0x07,
    0x12, 0x80, 0xe2, 0xeb, 0x27, 0xb2, 0x75, 0x09, 0x83, 0x2c, 0x1a, 0x1b, 0x6e, 0x5a, 0xa0, 0x52, 0x3b, 0xd6, 0xb3,
    0x29, 0xe3, 0x2f, 0x84, 0x53, 0xd1, 0x00, 0xed, 0x20, 0xfc, 0xb1, 0x5b, 0x6a, 0xcb, 0xbe, 0x39, 0x4a, 0x4c, 0x58,
    0xcf, 0xd0, 0xef, 0xaa, 0xfb, 0x43, 0x4d, 0x33, 0x85, 0x45, 0xf9, 0x02, 0x7f, 0x50, 0x3c, 0x9f, 0xa8, 0x51, 0xa3,
    0x40, 0x8f, 0x92, 0x9d, 0x38, 0xf5, 0xbc, 0xb6, 0xda, 0x21, 0x10, 0xff, 0xf3, 0xd2, 0xcd, 0x0c, 0x13, 0xec, 0x5f,
    0x97, 0x44, 0x17, 0xc4, 0xa7, 0x7e, 0x3d, 0x64, 0x5d, 0x19, 0x73, 0x60, 0x81, 0x4f, 0xdc, 0x22, 0x2a, 0x90, 0x88,
    0x46, 0xee, 0xb8, 0x14, 0xde, 0x5e, 0x0b, 0xdb, 0xe0, 0x32, 0x3a, 0x0a, 0x49, 0x06, 0x24, 0x5c, 0xc2, 0xd3, 0xac,
    0x62, 0x91, 0x95, 0xe4, 0x79, 0xe7, 0xc8, 0x37, 0x6d, 0x8d, 0xd5, 0x4e, 0xa9, 0x6c, 0x56, 0xf4, 0xea, 0x65, 0x7a,
    0xae, 0x08, 0xba, 0x78, 0x25, 0x2e, 0x1c, 0xa6, 0xb4, 0xc6, 0xe8, 0xdd, 0x74, 0x1f, 0x4b, 0xbd, 0x8b, 0x8a, 0x70,
    0x3e, 0xb5, 0x66, 0x48, 0x03, 0xf6, 0x0e, 0x61, 0x35, 0x57, 0xb9, 0x86, 0xc1, 0x1d, 0x9e, 0xe1, 0xf8, 0x98, 0x11,
    0x69, 0xd9, 0x8e, 0x94, 0x9b, 0x1e, 0x87, 0xe9, 0xce, 0x55, 0x28, 0xdf, 0x8c, 0xa1, 0x89, 0x0d, 0xbf, 0xe6, 0x42,
    0x68, 0x41, 0x99, 0x2d, 0x0f, 0xb0, 0x54, 0xbb, 0x16};

static uint8_t xtime(uint8_t x) { return uint8_t((x << 1) ^ ((x >> 7) * 0x1b)); }

static void aes128(const uint8_t key[16], const uint8_t in[16], uint8_t out[16]) {
	uint8_t rk[176];
	std::memcpy(rk, key, 16);
	uint8_t rcon = 1;
	for (int i = 16, rc = 0; i < 176; i += 4) {
		uint8_t t0 = rk[i - 4], t1 = rk[i - 3], t2 = rk[i - 2], t3 = rk[i - 1];
		if (i % 16 == 0) {
			const uint8_t k0 = t0;
			t0 = uint8_t(sbox[t1] ^ rcon);
			t1 = sbox[t2];
			t2 = sbox[t3];
			t3 = sbox[k0];
			rcon = xtime(rcon);
			(void)rc;
		}
		rk[i] = rk[i - 16] ^ t0;
		rk[i + 1] = rk[i - 15] ^ t1;
		rk[i + 2] = rk[i - 14] ^ t2;
		rk[i + 3] = rk[i - 13] ^ t3;
	}

	uint8_t s[16];
	std::memcpy(s, in, 16);
	for (int i = 0; i < 16; i++) {
		s[i] ^= rk[i];
	}
	for (int round = 1; round <= 10; round++) {
		uint8_t t[16];
		for (int i = 0; i < 16; i++) {
			t[i] = sbox[s[i]];
		}
		uint8_t u[16] = {t[0],  t[5],  t[10], t[15], t[4],  t[9],  t[14], t[3],
		                 t[8],  t[13], t[2],  t[7],  t[12], t[1],  t[6],  t[11]};
		if (round != 10) {
			for (int c = 0; c < 4; c++) {
				const uint8_t a0 = u[c * 4], a1 = u[c * 4 + 1], a2 = u[c * 4 + 2], a3 = u[c * 4 + 3];
				u[c * 4] = uint8_t(xtime(a0) ^ xtime(a1) ^ a1 ^ a2 ^ a3);
				u[c * 4 + 1] = uint8_t(a0 ^ xtime(a1) ^ xtime(a2) ^ a2 ^ a3);
				u[c * 4 + 2] = uint8_t(a0 ^ a1 ^ xtime(a2) ^ xtime(a3) ^ a3);
				u[c * 4 + 3] = uint8_t(xtime(a0) ^ a0 ^ a1 ^ a2 ^ xtime(a3));
			}
		}
		for (int i = 0; i < 16; i++) {
			s[i] = uint8_t(u[i] ^ rk[round * 16 + i]);
		}
	}
	std::memcpy(out, s, 16);
}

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
	const size_t rem = len - off;
	std::memcpy(block, data + off, rem);
	block[rem] = 0x80;
	if (rem >= 56) {
		std::memset(block + rem + 1, 0, 63 - rem);
		process(block);
		std::memset(block, 0, 56);
	} else {
		std::memset(block + rem + 1, 0, 55 - rem);
	}
	const uint64_t bits = uint64_t(len) * 8;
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
	uint8_t k[64]{};
	if (keyLen > 64) {
		sha1(key, keyLen, k);
	} else {
		std::memcpy(k, key, keyLen);
	}
	uint8_t ipad[64], opad[64];
	for (int i = 0; i < 64; i++) {
		ipad[i] = uint8_t(k[i] ^ 0x36);
		opad[i] = uint8_t(k[i] ^ 0x5c);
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

static void kdf(uint8_t label, const uint8_t mk[16], const uint8_t masterSalt[14], uint8_t *out, int outLen) {
	uint8_t prfIn[16]{};
	std::memcpy(prfIn, masterSalt, 14);
	prfIn[7] ^= label;
	int n = 0;
	uint16_t ctr = 0;
	while (n < outLen) {
		prfIn[14] = uint8_t(ctr >> 8);
		prfIn[15] = uint8_t(ctr);
		uint8_t block[16];
		aes128(mk, prfIn, block);
		const int take = outLen - n < 16 ? outLen - n : 16;
		std::memcpy(out + n, block, size_t(take));
		n += take;
		ctr++;
	}
}

static void inc128(uint8_t c[16]) {
	for (int i = 15; i >= 0; i--) {
		if (++c[i] != 0) {
			break;
		}
	}
}

static int rtpHeaderLen(const uint8_t *pkt, size_t len) {
	if (len < 12 || (pkt[0] & 0xC0) != 0x80) {
		return -1;
	}
	int hdr = 12 + 4 * (pkt[0] & 0x0f);
	if (pkt[0] & 0x10) {
		if (len < size_t(hdr + 4)) {
			return -1;
		}
		hdr += 4 + 4 * ((pkt[hdr + 2] << 8) | pkt[hdr + 3]);
	}
	if (hdr < 12 || size_t(hdr) > len) {
		return -1;
	}
	return hdr;
}

void WebrtcSrtp::reset() {
	haveKeys = false;
	authFails = 0;
	for (auto &s : streams) {
		s = Stream{};
	}
}

bool WebrtcSrtp::install(const uint8_t masterKey[16], const uint8_t masterSalt[14], int tagLen) {
	reset();
	if (!masterKey || !masterSalt || (tagLen != 10 && tagLen != 4)) {
		return false;
	}
	kdf(0x00, masterKey, masterSalt, encKey, 16);
	kdf(0x01, masterKey, masterSalt, authKey, 20);
	kdf(0x02, masterKey, masterSalt, salt, 14);
	tagBytes = tagLen;
	haveKeys = true;
	return true;
}

WebrtcSrtp::Stream &WebrtcSrtp::stream(uint32_t ssrc) {
	for (auto &s : streams) {
		if (s.seen && s.ssrc == ssrc) {
			return s;
		}
	}
	for (auto &s : streams) {
		if (!s.seen) {
			s.ssrc = ssrc;
			s.roc = 0;
			s.seq = 0;
			s.seen = true;
			return s;
		}
	}
	streams[0].ssrc = ssrc;
	streams[0].roc = 0;
	streams[0].seq = 0;
	streams[0].seen = true;
	return streams[0];
}

uint32_t WebrtcSrtp::guessRoc(Stream &s, uint16_t seq) const {
	if (!s.seen) {
		return 0;
	}
	if (s.seq > 0x8000 && seq < 0x2000) {
		return s.roc + 1;
	}
	if (s.seq < 0x2000 && seq > 0x8000) {
		return s.roc > 0 ? s.roc - 1 : 0;
	}
	return s.roc;
}

bool WebrtcSrtp::crypt(uint8_t *payload, size_t len, uint32_t ssrc, uint16_t seq, uint32_t roc) {
	uint8_t ctr[16]{};
	std::memcpy(ctr, salt, 14);
	ctr[4] ^= uint8_t(ssrc >> 24);
	ctr[5] ^= uint8_t(ssrc >> 16);
	ctr[6] ^= uint8_t(ssrc >> 8);
	ctr[7] ^= uint8_t(ssrc);
	ctr[8] ^= uint8_t(roc >> 24);
	ctr[9] ^= uint8_t(roc >> 16);
	ctr[10] ^= uint8_t(roc >> 8);
	ctr[11] ^= uint8_t(roc);
	ctr[12] ^= uint8_t(seq >> 8);
	ctr[13] ^= uint8_t(seq);
	size_t off = 0;
	while (off < len) {
		uint8_t ks[16];
		aes128(encKey, ctr, ks);
		const size_t take = len - off < 16 ? len - off : 16;
		for (size_t i = 0; i < take; i++) {
			payload[off + i] ^= ks[i];
		}
		off += take;
		inc128(ctr);
	}
	return true;
}

void WebrtcSrtp::makeAuth(const uint8_t *pkt, size_t bodyLen, uint32_t roc, uint8_t *tag) const {
	std::vector<uint8_t> msg(bodyLen + 4);
	std::memcpy(msg.data(), pkt, bodyLen);
	msg[bodyLen] = uint8_t(roc >> 24);
	msg[bodyLen + 1] = uint8_t(roc >> 16);
	msg[bodyLen + 2] = uint8_t(roc >> 8);
	msg[bodyLen + 3] = uint8_t(roc);
	uint8_t mac[20];
	hmacSha1(authKey, 20, msg.data(), msg.size(), mac);
	std::memcpy(tag, mac, size_t(tagBytes));
}

bool WebrtcSrtp::checkAuth(const uint8_t *pkt, size_t bodyLen, uint32_t roc, const uint8_t *tag) const {
	uint8_t expect[10];
	makeAuth(pkt, bodyLen, roc, expect);
	uint8_t diff = 0;
	for (int i = 0; i < tagBytes; i++) {
		diff |= uint8_t(expect[i] ^ tag[i]);
	}
	return diff == 0;
}

bool WebrtcSrtp::unprotect(std::vector<uint8_t> &pkt) {
	if (!haveKeys || pkt.size() < size_t(12 + tagBytes)) {
		return false;
	}
	const int hdr = rtpHeaderLen(pkt.data(), pkt.size() - size_t(tagBytes));
	if (hdr < 12) {
		return false;
	}
	const size_t body = pkt.size() - size_t(tagBytes);
	const uint32_t ssrc = (uint32_t(pkt[8]) << 24) | (uint32_t(pkt[9]) << 16) | (uint32_t(pkt[10]) << 8) | pkt[11];
	const uint16_t seq = uint16_t((pkt[2] << 8) | pkt[3]);
	Stream &st = stream(ssrc);
	const uint32_t roc = guessRoc(st, seq);
	if (!checkAuth(pkt.data(), body, roc, pkt.data() + body)) {
		authFails++;
		return false;
	}
	if (body > size_t(hdr)) {
		crypt(pkt.data() + hdr, body - size_t(hdr), ssrc, seq, roc);
	}
	if (pkt[0] & 0x20) {
		const uint8_t pad = pkt[body - 1];
		if (pad == 0 || size_t(hdr) + pad > body) {
			return false;
		}
		pkt.resize(body - pad);
		pkt[0] = uint8_t(pkt[0] & ~0x20);
	} else {
		pkt.resize(body);
	}
	st.seq = seq;
	st.roc = roc;
	st.seen = true;
	st.ssrc = ssrc;
	return true;
}

bool WebrtcSrtp::protect(std::vector<uint8_t> &pkt, uint32_t roc) {
	if (!haveKeys) {
		return false;
	}
	const int hdr = rtpHeaderLen(pkt.data(), pkt.size());
	if (hdr < 12) {
		return false;
	}
	const uint32_t ssrc = (uint32_t(pkt[8]) << 24) | (uint32_t(pkt[9]) << 16) | (uint32_t(pkt[10]) << 8) | pkt[11];
	const uint16_t seq = uint16_t((pkt[2] << 8) | pkt[3]);
	if (pkt.size() > size_t(hdr)) {
		crypt(pkt.data() + hdr, pkt.size() - size_t(hdr), ssrc, seq, roc);
	}
	uint8_t tag[10];
	makeAuth(pkt.data(), pkt.size(), roc, tag);
	pkt.insert(pkt.end(), tag, tag + tagBytes);
	return true;
}

bool srtpSelfCheck() {
	const uint8_t nistIn[16] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77,
	                            0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};
	const uint8_t nistKey[16] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
	                             0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f};
	const uint8_t nistOut[16] = {0x69, 0xc4, 0xe0, 0xd8, 0x6a, 0x7b, 0x04, 0x30,
	                             0xd8, 0xcd, 0xb7, 0x80, 0x70, 0xb4, 0xc5, 0x5a};
	uint8_t got[16];
	aes128(nistKey, nistIn, got);
	if (std::memcmp(got, nistOut, 16) != 0) {
		return false;
	}
	WebrtcSrtp s;
	const uint8_t mk[16] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
	                        0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f};
	const uint8_t salt[14] = {0xa0, 0xa1, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xab, 0xac, 0xad};
	if (!s.install(mk, salt, 10)) {
		return false;
	}
	std::vector<uint8_t> pkt = {0x80, 0x6f, 0x00, 0x01, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x2a,
	                            0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b};
	const std::vector<uint8_t> plain = pkt;
	if (!s.protect(pkt) || pkt.size() != plain.size() + 10) {
		return false;
	}
	WebrtcSrtp r;
	if (!r.install(mk, salt, 10) || !r.unprotect(pkt) || pkt != plain) {
		return false;
	}
	pkt = plain;
	s.protect(pkt);
	pkt[14] ^= 0x01;
	return !r.unprotect(pkt);
}

} // namespace Fluxer
