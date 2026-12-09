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

bool hasUnsafeUrlChar(const std::string &value) { return value.find_first_of(" \t\r\n\\@") != std::string::npos; }

bool isHostChar(char c) {
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-';
}

bool readSecureEndpoint(const rapidjson::Value &object, const char *key, bool websocket, std::string &output) {
	if (!object.HasMember(key) || !object[key].IsString()) {
		return false;
	}
	std::string value = trimTrailingSlash(object[key].GetString());
	if (value.empty() || hasUnsafeUrlChar(value) || !(hasScheme(value, websocket ? "wss://" : "https://"))) {
		return false;
	}
	output = value;
	return true;
}

void ensureApiVersion(std::string &api) {
	if (api.size() < 3 || api.compare(api.size() - 3, 3, "/v1") != 0) {
		api += "/v1";
	}
}

bool readApiBase(const rapidjson::Value &values, std::string &api) {
	const char *keys[] = {"api_public", "api_client", "api"};
	for (const char *key : keys) {
		if (readSecureEndpoint(values, key, false, api)) {
			ensureApiVersion(api);
			return true;
		}
	}
	return false;
}

bool parseHttpsOrigin(const std::string &raw, std::string &origin) {
	if (raw.empty() || hasUnsafeUrlChar(raw) || !hasScheme(raw, "https://")) {
		return false;
	}
	const std::string rest = trimTrailingSlash(raw.substr(8));
	if (rest.empty() || rest.find('/') != std::string::npos || rest.find('?') != std::string::npos ||
	    rest.find('#') != std::string::npos) {
		return false;
	}
	const size_t colon = rest.find(':');
	const std::string host = colon == std::string::npos ? rest : rest.substr(0, colon);
	if (host.empty()) {
		return false;
	}
	for (char c : host) {
		if (!isHostChar(c)) {
			return false;
		}
	}
	if (colon != std::string::npos) {
		const std::string port = rest.substr(colon + 1);
		if (port.empty() || port.size() > 5) {
			return false;
		}
		for (char c : port) {
			if (c < '0' || c > '9') {
				return false;
			}
		}
	}
	origin = "https://" + rest;
	return true;
}

bool readWebappOrigin(const rapidjson::Value &object, std::string &origin) {
	if (!object.HasMember("webapp") || !object["webapp"].IsString()) {
		return false;
	}
	return parseHttpsOrigin(object["webapp"].GetString(), origin);
}
} // namespace

EndpointConfig::EndpointConfig() { reset(); }

EndpointConfig &EndpointConfig::getInstance() {
	static EndpointConfig instance;
	return instance;
}

const char *EndpointConfig::discoveryUrl() { return "https://fluxer.com/.well-known/fluxer"; }

void EndpointConfig::reset() {
	apiBase = "https://fluxer.com/api/v1";
	gatewayBase = "wss://gateway.fluxer.com";
	mediaBase = "https://fluxerusercontent.com";
	staticBase = "https://fluxerstatic.com";
	webappBase = "https://fluxer.com";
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
	std::string webappValue;
	const bool hasWebapp = readWebappOrigin(values, webappValue);
	if (!readApiBase(values, api) || !readSecureEndpoint(values, "gateway", true, gatewayValue) ||
	    !readSecureEndpoint(values, "media", false, mediaValue) ||
	    !readSecureEndpoint(values, "static_cdn", false, staticValue)) {
		error = "Fluxer discovery returned an unsafe or incomplete endpoint set";
		return false;
	}

	apiBase = api;
	gatewayBase = gatewayValue;
	mediaBase = mediaValue;
	staticBase = staticValue;
	if (hasWebapp) {
		webappBase = webappValue;
	}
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

std::string EndpointConfig::webOrigin() const {
	std::string origin;
	if (parseHttpsOrigin(webappBase, origin)) {
		return origin;
	}
	return "https://fluxer.com";
}

std::string EndpointConfig::webapp(const std::string &path) const { return join(webOrigin(), path); }

} // namespace Fluxer
