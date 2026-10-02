#include "fluxer/endpoints.h"
#include "fluxer/protocol.h"
#include <cassert>
#include <iostream>

int main() {
	Fluxer::EndpointConfig endpoints;
	assert(endpoints.api("/auth/login") == "https://api.fluxer.app/v1/auth/login");
	assert(endpoints.gateway() == "wss://gateway.fluxer.app?v=1&encoding=json&compress=none");

	const std::string discovery = R"({
		"endpoints": {
			"api_public": "https://chat.example/api/",
			"gateway": "wss://gateway.example/",
			"media": "https://media.example/",
			"static_cdn": "https://static.example/"
		}
	})";
	std::string error;
	assert(endpoints.applyDiscovery(discovery, error));
	assert(error.empty());
	assert(endpoints.api("/channels/1/messages") == "https://chat.example/api/v1/channels/1/messages");
	assert(endpoints.gateway() == "wss://gateway.example?v=1&encoding=json&compress=none");
	assert(endpoints.media("/avatars/1/a.png") == "https://media.example/avatars/1/a.png");

	assert(!endpoints.applyDiscovery(R"({"endpoints":{"gateway":"http://unsafe.example"}})", error));
	assert(!error.empty());

	Fluxer::GatewayEnvelope envelope;
	assert(Fluxer::parseGatewayEnvelope(R"({"op":10,"d":{"heartbeat_interval":41250}})", envelope, error));
	assert(envelope.op == 10);
	assert(envelope.sequence == 0);
	assert(envelope.event.empty());
	assert(Fluxer::parseGatewayEnvelope(R"({"op":0,"s":42,"t":"MESSAGE_CREATE","d":{}})", envelope, error));
	assert(envelope.sequence == 42);
	assert(envelope.event == "MESSAGE_CREATE");
	assert(!Fluxer::parseGatewayEnvelope(R"({"op":"HELLO"})", envelope, error));

	const std::string identify = Fluxer::buildIdentifyPayload("flx_test", "en-US");
	assert(identify.find(R"("op":2)") != std::string::npos);
	assert(identify.find(R"("token":"flx_test")") != std::string::npos);
	assert(identify.find(R"("browser":"FluxDS")") != std::string::npos);
	assert(identify.find(R"("locale":"en-US")") != std::string::npos);
	const std::string lazy = Fluxer::buildLazyRequestPayload("guild", "channel");
	assert(lazy.find(R"("op":14)") != std::string::npos);
	assert(lazy.find(R"("subscriptions":{"guild":{"active":true,"sync":true)") != std::string::npos);
	assert(lazy.find(R"("member_list_channels":{"channel":[[0,99]]})") != std::string::npos);

	const std::string login = Fluxer::buildLoginPayload("person@example.com", "secret");
	assert(login == R"({"email":"person@example.com","password":"secret"})");
	const std::string mfa = Fluxer::buildMfaPayload("ticket", "123456");
	assert(mfa == R"({"ticket":"ticket","code":"123456"})");

	Fluxer::AuthResponse auth;
	assert(Fluxer::parseAuthResponse(R"({"token":"flx_abc","user_id":"1"})", auth, error));
	assert(auth.token == "flx_abc");
	assert(!auth.mfaRequired);
	assert(Fluxer::parseAuthResponse(
	    R"({"mfa":true,"ticket":"mfa_ticket","totp":true,"webauthn":false,"allowed_methods":["totp"]})", auth, error));
	assert(auth.mfaRequired);
	assert(auth.totpSupported);
	assert(auth.ticket == "mfa_ticket");
	assert(!Fluxer::parseAuthResponse(R"({"mfa":true,"ticket":"mfa_ticket","totp":false})", auth, error));

	std::cout << "Fluxer protocol checks passed\n";
	return 0;
}
