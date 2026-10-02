#include "fluxer/endpoints.h"
#include <rapidjson/document.h>

namespace Fluxer {

namespace {
std::string trimTrailingSlash(std::string value) {
	while (!value.empty() && value.back() == '/') {
		value.pop_back();
	}
	return value;
}

bool hasScheme(const std::string &value, const char *scheme) { return value.rfind(scheme, 0) == 0; }

bool readSecureEndpoint(const rapidjson::Value &object, const char *key, bool websocket, std::string &output) {
	if (!object.HasMember(key) || !object[key].IsString()) {
		return false;
	}
	std::string value = trimTrailingSlash(object[key].GetString());
	if (value.empty() || !(hasScheme(value, websocket ? "wss://" : "https://"))) {
		return false;
	}
	output = value;
	return true;
}
} // namespace

EndpointConfig::EndpointConfig() { reset(); }

EndpointConfig &EndpointConfig::getInstance() {
	static EndpointConfig instance;
	return instance;
}

const char *EndpointConfig::discoveryUrl() { return "https://api.fluxer.app/.well-known/fluxer"; }

void EndpointConfig::reset() {
	apiBase = "https://api.fluxer.app/v1";
	gatewayBase = "wss://gateway.fluxer.app";
	mediaBase = "https://fluxerusercontent.com";
	staticBase = "https://fluxerstatic.com";
}

bool EndpointConfig::applyDiscovery(const std::string &json, std::string &error) {
	rapidjson::Document doc;
	doc.Parse(json.c_str());
	if (doc.HasParseError() || !doc.IsObject() || !doc.HasMember("endpoints") || !doc["endpoints"].IsObject()) {
		error = "Invalid Fluxer discovery response";
		return false;
	}

	const auto &values = doc["endpoints"];
	std::string api;
	std::string gatewayValue;
	std::string mediaValue;
	std::string staticValue;
	const char *apiKey = values.HasMember("api_public") ? "api_public" : "api";
	if (!readSecureEndpoint(values, apiKey, false, api) || !readSecureEndpoint(values, "gateway", true, gatewayValue) ||
	    !readSecureEndpoint(values, "media", false, mediaValue) ||
	    !readSecureEndpoint(values, "static_cdn", false, staticValue)) {
		error = "Fluxer discovery returned an unsafe or incomplete endpoint set";
		return false;
	}

	if (api.size() < 3 || api.compare(api.size() - 3, 3, "/v1") != 0) {
		api += "/v1";
	}
	apiBase = api;
	gatewayBase = gatewayValue;
	mediaBase = mediaValue;
	staticBase = staticValue;
	error.clear();
	return true;
}

std::string EndpointConfig::join(const std::string &base, const std::string &path) {
	if (path.empty()) {
		return base;
	}
	return base + (path.front() == '/' ? path : "/" + path);
}

std::string EndpointConfig::api(const std::string &path) const { return join(apiBase, path); }

std::string EndpointConfig::gateway() const { return gatewayBase + "?v=1&encoding=json&compress=none"; }

std::string EndpointConfig::media(const std::string &path) const { return join(mediaBase, path); }

std::string EndpointConfig::staticCdn(const std::string &path) const { return join(staticBase, path); }

} // namespace Fluxer
