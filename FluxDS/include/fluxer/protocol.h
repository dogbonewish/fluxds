#ifndef FLUXER_PROTOCOL_H
#define FLUXER_PROTOCOL_H

#include <cstdint>
#include <string>

namespace Fluxer {

struct GatewayEnvelope {
	int op = -1;
	uint64_t sequence = 0;
	std::string event;
};

struct AuthResponse {
	std::string token;
	std::string ticket;
	bool mfaRequired = false;
	bool totpSupported = false;
};

bool parseGatewayEnvelope(const std::string &json, GatewayEnvelope &envelope, std::string &error);
std::string buildIdentifyPayload(const std::string &token, const std::string &locale);
std::string buildLazyRequestPayload(const std::string &guildId, const std::string &channelId);
std::string buildLoginPayload(const std::string &email, const std::string &password);
std::string buildMfaPayload(const std::string &ticket, const std::string &code);
bool parseAuthResponse(const std::string &json, AuthResponse &response, std::string &error);

} // namespace Fluxer

#endif
