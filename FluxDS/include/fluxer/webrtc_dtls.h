#ifndef WEBRTC_DTLS_H
#define WEBRTC_DTLS_H

#include <netinet/in.h>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace Fluxer {

struct DtlsSrtpKeys {
	uint8_t clientKey[16]{};
	uint8_t serverKey[16]{};
	uint8_t clientSalt[14]{};
	uint8_t serverSalt[14]{};
	int tagLen = 10;
	bool ready = false;
};

class WebrtcDtls {
  public:
	~WebrtcDtls();
	bool ensureCert();
	const std::string &fingerprint() const { return fp; }
	void start(int udpFd, const sockaddr_in &peer);
	void push(const uint8_t *data, size_t len, const sockaddr_in &from);
	void poll();
	bool connected() const { return up; }
	bool exportSrtp(DtlsSrtpKeys &out);
	void saveExport(const unsigned char *ms, const unsigned char *clientRandom, const unsigned char *serverRandom,
	                int prf);
	void stop();

  private:
	static int sendCb(void *ctx, const unsigned char *buf, size_t len);
	static int recvCb(void *ctx, unsigned char *buf, size_t len);
	static void setTimer(void *ctx, uint32_t intMs, uint32_t finMs);
	static int getTimer(void *ctx);
	void handshakeOnce();
	void deriveSrtp();

	std::string fp;
	bool haveCert = false;
	bool started = false;
	bool up = false;
	int fd = -1;
	sockaddr_in peer{};
	std::vector<std::vector<uint8_t>> rx;
	uint64_t timerStart = 0;
	uint32_t timerInt = 0;
	uint32_t timerFin = 0;
	void *ssl = nullptr;
	void *conf = nullptr;
	void *ctr = nullptr;
	void *ent = nullptr;
	void *cert = nullptr;
	void *pkey = nullptr;
	uint8_t masterSecret[48]{};
	uint8_t clientRandom[32]{};
	uint8_t serverRandom[32]{};
	int prfType = 0;
	bool haveExport = false;
	DtlsSrtpKeys srtpKeys;
};

} // namespace Fluxer

#endif
