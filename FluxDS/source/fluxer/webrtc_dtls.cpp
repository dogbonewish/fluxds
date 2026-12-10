#include "fluxer/webrtc_dtls.h"
#include "fluxer/webrtc_sdp.h"
#include "log.h"
#include <3ds.h>
#include <arpa/inet.h>
#include <mbedtls/bignum.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/ecp.h>
#include <mbedtls/entropy.h>
#include <mbedtls/error.h>
#include <mbedtls/pk.h>
#include <mbedtls/sha256.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>
#include <sys/socket.h>
#include <cstring>
#include <vector>

namespace Fluxer {

static void mbedErr(const char *what, int ret) {
	char buf[80];
	mbedtls_strerror(ret, buf, sizeof(buf));
	Logger::log("[Voice] %s %d %s", what, ret, buf);
}

WebrtcDtls::~WebrtcDtls() { stop(); }

bool WebrtcDtls::ensureCert() {
	if (haveCert) {
		return true;
	}
	auto *e = new mbedtls_entropy_context;
	auto *c = new mbedtls_ctr_drbg_context;
	auto *k = new mbedtls_pk_context;
	auto *crt = new mbedtls_x509_crt;
	mbedtls_entropy_init(e);
	mbedtls_ctr_drbg_init(c);
	mbedtls_pk_init(k);
	mbedtls_x509_crt_init(crt);
	int ret = mbedtls_ctr_drbg_seed(c, mbedtls_entropy_func, e,
	                                reinterpret_cast<const unsigned char *>("fluxds-dtls"), 11);
	if (ret != 0) {
		mbedErr("dtls rng", ret);
		delete e;
		delete c;
		delete k;
		delete crt;
		return false;
	}
	ret = mbedtls_pk_setup(k, mbedtls_pk_info_from_type(MBEDTLS_PK_ECKEY));
	if (ret == 0) {
		ret = mbedtls_ecp_gen_key(MBEDTLS_ECP_DP_SECP256R1, mbedtls_pk_ec(*k), mbedtls_ctr_drbg_random, c);
	}
	if (ret != 0) {
		mbedErr("dtls ecdsa", ret);
		mbedtls_pk_free(k);
		mbedtls_ctr_drbg_free(c);
		mbedtls_entropy_free(e);
		mbedtls_x509_crt_free(crt);
		delete e;
		delete c;
		delete k;
		delete crt;
		return false;
	}

	mbedtls_x509write_cert wr;
	mbedtls_x509write_crt_init(&wr);
	mbedtls_mpi serial;
	mbedtls_mpi_init(&serial);
	mbedtls_mpi_lset(&serial, static_cast<int>(osGetTime() & 0x7fffffff) | 1);
	mbedtls_x509write_crt_set_subject_key(&wr, k);
	mbedtls_x509write_crt_set_issuer_key(&wr, k);
	mbedtls_x509write_crt_set_subject_name(&wr, "CN=fluxds");
	mbedtls_x509write_crt_set_issuer_name(&wr, "CN=fluxds");
	mbedtls_x509write_crt_set_version(&wr, MBEDTLS_X509_CRT_VERSION_3);
	mbedtls_x509write_crt_set_md_alg(&wr, MBEDTLS_MD_SHA256);
	mbedtls_x509write_crt_set_serial(&wr, &serial);
	mbedtls_x509write_crt_set_validity(&wr, "20200101000000", "20350101000000");

	std::vector<unsigned char> der(2048);
	ret = mbedtls_x509write_crt_der(&wr, der.data(), der.size(), mbedtls_ctr_drbg_random, c);
	mbedtls_x509write_crt_free(&wr);
	mbedtls_mpi_free(&serial);
	if (ret < 0) {
		mbedErr("dtls crt", ret);
		mbedtls_pk_free(k);
		mbedtls_ctr_drbg_free(c);
		mbedtls_entropy_free(e);
		mbedtls_x509_crt_free(crt);
		delete e;
		delete c;
		delete k;
		delete crt;
		return false;
	}
	const unsigned char *p = der.data() + der.size() - ret;
	const int n = mbedtls_x509_crt_parse_der(crt, p, static_cast<size_t>(ret));
	if (n != 0) {
		mbedErr("dtls parse", n);
		mbedtls_pk_free(k);
		mbedtls_ctr_drbg_free(c);
		mbedtls_entropy_free(e);
		mbedtls_x509_crt_free(crt);
		delete e;
		delete c;
		delete k;
		delete crt;
		return false;
	}
	uint8_t hash[32];
	mbedtls_sha256_ret(p, static_cast<size_t>(ret), hash, 0);
	fp = formatSha256Fingerprint(hash);
	ent = e;
	ctr = c;
	pkey = k;
	cert = crt;
	haveCert = true;
	Logger::log("[Voice] dtls cert %s", fp.c_str());
	return true;
}

void WebrtcDtls::saveExport(const unsigned char *ms, const unsigned char *cr, const unsigned char *sr, int prf) {
	if (!ms || !cr || !sr) {
		return;
	}
	std::memcpy(masterSecret, ms, 48);
	std::memcpy(clientRandom, cr, 32);
	std::memcpy(serverRandom, sr, 32);
	prfType = prf;
	haveExport = true;
}

void WebrtcDtls::deriveSrtp() {
	srtpKeys.ready = false;
	if (!haveExport) {
		Logger::log("[Voice] dtls srtp export missing");
		return;
	}
	unsigned char seed[64];
	std::memcpy(seed, clientRandom, 32);
	std::memcpy(seed + 32, serverRandom, 32);
	unsigned char km[60];
	const int ret = mbedtls_ssl_tls_prf(static_cast<mbedtls_tls_prf_types>(prfType), masterSecret, 48,
	                                    "EXTRACTOR-dtls_srtp", seed, 64, km, 60);
	if (ret != 0) {
		mbedErr("dtls srtp prf", ret);
		return;
	}
	std::memcpy(srtpKeys.clientKey, km, 16);
	std::memcpy(srtpKeys.serverKey, km + 16, 16);
	std::memcpy(srtpKeys.clientSalt, km + 32, 14);
	std::memcpy(srtpKeys.serverSalt, km + 46, 14);
	srtpKeys.ready = true;
}

bool WebrtcDtls::exportSrtp(DtlsSrtpKeys &out) {
	if (!srtpKeys.ready) {
		return false;
	}
	out = srtpKeys;
	return true;
}

void WebrtcDtls::stop() {
	started = false;
	up = false;
	haveExport = false;
	srtpKeys = {};
	rx.clear();
	fd = -1;
	if (ssl) {
		mbedtls_ssl_free(static_cast<mbedtls_ssl_context *>(ssl));
		delete static_cast<mbedtls_ssl_context *>(ssl);
		ssl = nullptr;
	}
	if (conf) {
		mbedtls_ssl_config_free(static_cast<mbedtls_ssl_config *>(conf));
		delete static_cast<mbedtls_ssl_config *>(conf);
		conf = nullptr;
	}
}

void WebrtcDtls::start(int udpFd, const sockaddr_in &dest) {
	if (!haveCert || udpFd < 0) {
		return;
	}
	if (started) {
		peer = dest;
		fd = udpFd;
		return;
	}
	stop();
	fd = udpFd;
	peer = dest;
	auto *s = new mbedtls_ssl_context;
	auto *cf = new mbedtls_ssl_config;
	mbedtls_ssl_init(s);
	mbedtls_ssl_config_init(cf);
	int ret = mbedtls_ssl_config_defaults(cf, MBEDTLS_SSL_IS_SERVER, MBEDTLS_SSL_TRANSPORT_DATAGRAM,
	                                      MBEDTLS_SSL_PRESET_DEFAULT);
	if (ret != 0) {
		mbedErr("dtls cfg", ret);
		delete s;
		delete cf;
		return;
	}
	mbedtls_ssl_conf_authmode(cf, MBEDTLS_SSL_VERIFY_NONE);
	mbedtls_ssl_conf_rng(cf, mbedtls_ctr_drbg_random, ctr);
	mbedtls_ssl_conf_own_cert(cf, static_cast<mbedtls_x509_crt *>(cert), static_cast<mbedtls_pk_context *>(pkey));
	mbedtls_ssl_conf_dtls_cookies(cf, nullptr, nullptr, nullptr);
#if defined(MBEDTLS_SSL_EXPORT_KEYS)
	mbedtls_ssl_conf_export_keys_ext_cb(cf, [](void *ctx, const unsigned char *ms, const unsigned char *, size_t,
	                                           size_t, size_t, const unsigned char cr[32], const unsigned char sr[32],
	                                           mbedtls_tls_prf_types prf) -> int {
		static_cast<WebrtcDtls *>(ctx)->saveExport(ms, cr, sr, int(prf));
		return 0;
	}, this);
#endif
#if defined(MBEDTLS_SSL_DTLS_SRTP)
	static const mbedtls_ssl_srtp_profile profiles[] = {
	    MBEDTLS_TLS_SRTP_AES128_CM_HMAC_SHA1_80, MBEDTLS_TLS_SRTP_AES128_CM_HMAC_SHA1_32, MBEDTLS_TLS_SRTP_UNSET};
	mbedtls_ssl_conf_dtls_srtp_protection_profiles(cf, profiles);
#endif
	ret = mbedtls_ssl_setup(s, cf);
	if (ret != 0) {
		mbedErr("dtls setup", ret);
		mbedtls_ssl_free(s);
		mbedtls_ssl_config_free(cf);
		delete s;
		delete cf;
		return;
	}
	mbedtls_ssl_set_bio(s, this, sendCb, recvCb, nullptr);
	mbedtls_ssl_set_timer_cb(s, this, setTimer, getTimer);
	ssl = s;
	conf = cf;
	started = true;
#if defined(MBEDTLS_SSL_DTLS_SRTP)
	Logger::log("[Voice] dtls server %s:%d srtp=1", inet_ntoa(peer.sin_addr), (int)ntohs(peer.sin_port));
#else
	Logger::log("[Voice] dtls server %s:%d srtp=0", inet_ntoa(peer.sin_addr), (int)ntohs(peer.sin_port));
#endif
}

void WebrtcDtls::push(const uint8_t *data, size_t len, const sockaddr_in &from) {
	if (!data || len == 0) {
		return;
	}
	peer = from;
	if (rx.size() < 8) {
		rx.emplace_back(data, data + len);
	}
	if (!started && fd >= 0) {
		start(fd, from);
	}
	handshakeOnce();
}

void WebrtcDtls::poll() {
	if (started && !up) {
		handshakeOnce();
	}
}

void WebrtcDtls::handshakeOnce() {
	if (!started || up || !ssl) {
		return;
	}
	const int ret = mbedtls_ssl_handshake(static_cast<mbedtls_ssl_context *>(ssl));
	if (ret == 0) {
		up = true;
		deriveSrtp();
#if defined(MBEDTLS_SSL_DTLS_SRTP)
		mbedtls_dtls_srtp_info info;
		mbedtls_ssl_get_dtls_srtp_negotiation_result(static_cast<mbedtls_ssl_context *>(ssl), &info);
		if (info.chosen_dtls_srtp_profile == MBEDTLS_TLS_SRTP_AES128_CM_HMAC_SHA1_32) {
			srtpKeys.tagLen = 4;
		}
		Logger::log("[Voice] dtls up srtp=%u keys=%d", (unsigned)info.chosen_dtls_srtp_profile,
		            srtpKeys.ready ? 1 : 0);
#else
		Logger::log("[Voice] dtls up keys=%d", srtpKeys.ready ? 1 : 0);
#endif
		return;
	}
	if (ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE) {
		return;
	}
	mbedErr("dtls hs", ret);
	stop();
}

int WebrtcDtls::sendCb(void *ctx, const unsigned char *buf, size_t len) {
	auto *self = static_cast<WebrtcDtls *>(ctx);
	if (self->fd < 0) {
		return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
	}
	const int n = sendto(self->fd, buf, len, 0, reinterpret_cast<sockaddr *>(&self->peer), sizeof(self->peer));
	if (n < 0) {
		return MBEDTLS_ERR_SSL_WANT_WRITE;
	}
	return n;
}

int WebrtcDtls::recvCb(void *ctx, unsigned char *buf, size_t len) {
	auto *self = static_cast<WebrtcDtls *>(ctx);
	if (self->rx.empty()) {
		return MBEDTLS_ERR_SSL_WANT_READ;
	}
	const auto pkt = std::move(self->rx.front());
	self->rx.erase(self->rx.begin());
	const size_t n = pkt.size() < len ? pkt.size() : len;
	std::memcpy(buf, pkt.data(), n);
	return int(n);
}

void WebrtcDtls::setTimer(void *ctx, uint32_t intMs, uint32_t finMs) {
	auto *self = static_cast<WebrtcDtls *>(ctx);
	self->timerStart = osGetTime();
	self->timerInt = intMs;
	self->timerFin = finMs;
}

int WebrtcDtls::getTimer(void *ctx) {
	auto *self = static_cast<WebrtcDtls *>(ctx);
	if (self->timerFin == 0) {
		return -1;
	}
	const uint64_t elapsed = osGetTime() - self->timerStart;
	if (elapsed >= self->timerFin) {
		return 2;
	}
	if (elapsed >= self->timerInt) {
		return 1;
	}
	return 0;
}

} // namespace Fluxer
