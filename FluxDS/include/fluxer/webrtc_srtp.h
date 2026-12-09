#ifndef WEBRTC_SRTP_H
#define WEBRTC_SRTP_H

#include <cstddef>
#include <cstdint>
#include <vector>

namespace Fluxer {

class WebrtcSrtp {
  public:
	bool install(const uint8_t masterKey[16], const uint8_t masterSalt[14], int tagLen);
	void reset();
	bool ready() const { return haveKeys; }
	int lastAuthFail() const { return authFails; }
	bool unprotect(std::vector<uint8_t> &pkt);
	bool protect(std::vector<uint8_t> &pkt, uint32_t roc = 0);

  private:
	struct Stream {
		uint32_t ssrc = 0;
		uint32_t roc = 0;
		uint16_t seq = 0;
		bool seen = false;
	};

	Stream &stream(uint32_t ssrc);
	uint32_t guessRoc(Stream &s, uint16_t seq) const;
	bool crypt(uint8_t *payload, size_t len, uint32_t ssrc, uint16_t seq, uint32_t roc);
	bool checkAuth(const uint8_t *pkt, size_t bodyLen, uint32_t roc, const uint8_t *tag) const;
	void makeAuth(const uint8_t *pkt, size_t bodyLen, uint32_t roc, uint8_t *tag) const;

	bool haveKeys = false;
	int tagBytes = 10;
	int authFails = 0;
	uint8_t encKey[16]{};
	uint8_t authKey[20]{};
	uint8_t salt[14]{};
	Stream streams[8];
};

bool srtpSelfCheck();

} // namespace Fluxer

#endif
