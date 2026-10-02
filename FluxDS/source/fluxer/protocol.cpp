#include "fluxer/protocol.h"
#include <rapidjson/document.h>
#include <rapidjson/stringbuffer.h>
#include <rapidjson/writer.h>

namespace Fluxer {

bool parseGatewayEnvelope(const std::string &json, GatewayEnvelope &envelope, std::string &error) {
	rapidjson::Document doc;
	doc.Parse(json.c_str());
	if (doc.HasParseError() || !doc.IsObject() || !doc.HasMember("op") || !doc["op"].IsInt()) {
		error = "Gateway payload is missing a numeric opcode";
		return false;
	}
	if (doc.HasMember("s") && !doc["s"].IsNull() && !doc["s"].IsUint64()) {
		error = "Gateway payload has an invalid sequence";
		return false;
	}
	if (doc.HasMember("t") && !doc["t"].IsNull() && !doc["t"].IsString()) {
		error = "Gateway payload has an invalid event name";
		return false;
	}

	envelope.op = doc["op"].GetInt();
	envelope.sequence = doc.HasMember("s") && doc["s"].IsUint64() ? doc["s"].GetUint64() : 0;
	envelope.event = doc.HasMember("t") && doc["t"].IsString() ? doc["t"].GetString() : "";
	error.clear();
	return true;
}

std::string buildIdentifyPayload(const std::string &token, const std::string &locale) {
	rapidjson::StringBuffer buffer;
	rapidjson::Writer<rapidjson::StringBuffer> writer(buffer);
	writer.StartObject();
	writer.Key("op");
	writer.Int(2);
	writer.Key("d");
	writer.StartObject();
	writer.Key("token");
	writer.String(token.c_str());
	writer.Key("properties");
	writer.StartObject();
	writer.Key("os");
	writer.String("Nintendo 3DS");
	writer.Key("browser");
	writer.String("FluxDS");
	writer.Key("device");
	writer.String("Nintendo 3DS");
	writer.Key("locale");
	writer.String(locale.c_str());
	writer.Key("user_agent");
	writer.String("FluxDS (Nintendo 3DS)");
	writer.Key("browser_version");
	writer.String("1");
	writer.Key("os_version");
	writer.String("3DS");
	writer.Key("build_version");
	writer.String("1");
	writer.EndObject();
	writer.Key("flags");
	writer.Int(0);
	writer.EndObject();
	writer.EndObject();
	return buffer.GetString();
}

std::string buildLazyRequestPayload(const std::string &guildId, const std::string &channelId) {
	rapidjson::StringBuffer buffer;
	rapidjson::Writer<rapidjson::StringBuffer> writer(buffer);
	writer.StartObject();
	writer.Key("op");
	writer.Int(14);
	writer.Key("d");
	writer.StartObject();
	writer.Key("subscriptions");
	writer.StartObject();
	writer.Key(guildId.c_str());
	writer.StartObject();
	writer.Key("active");
	writer.Bool(true);
	writer.Key("sync");
	writer.Bool(true);
	writer.Key("typing");
	writer.Bool(true);
	writer.Key("member_list_channels");
	writer.StartObject();
	writer.Key(channelId.c_str());
	writer.StartArray();
	writer.StartArray();
	writer.Int(0);
	writer.Int(99);
	writer.EndArray();
	writer.EndArray();
	writer.EndObject();
	writer.EndObject();
	writer.EndObject();
	writer.EndObject();
	writer.EndObject();
	return buffer.GetString();
}

std::string buildLoginPayload(const std::string &email, const std::string &password) {
	rapidjson::StringBuffer buffer;
	rapidjson::Writer<rapidjson::StringBuffer> writer(buffer);
	writer.StartObject();
	writer.Key("email");
	writer.String(email.c_str());
	writer.Key("password");
	writer.String(password.c_str());
	writer.EndObject();
	return buffer.GetString();
}

std::string buildMfaPayload(const std::string &ticket, const std::string &code) {
	rapidjson::StringBuffer buffer;
	rapidjson::Writer<rapidjson::StringBuffer> writer(buffer);
	writer.StartObject();
	writer.Key("ticket");
	writer.String(ticket.c_str());
	writer.Key("code");
	writer.String(code.c_str());
	writer.EndObject();
	return buffer.GetString();
}

bool parseAuthResponse(const std::string &json, AuthResponse &response, std::string &error) {
	rapidjson::Document doc;
	doc.Parse(json.c_str());
	if (doc.HasParseError() || !doc.IsObject()) {
		error = "Invalid authentication response";
		return false;
	}

	response = AuthResponse();
	if (doc.HasMember("token") && doc["token"].IsString()) {
		response.token = doc["token"].GetString();
		error.clear();
		return true;
	}
	if (doc.HasMember("mfa") && doc["mfa"].IsBool() && doc["mfa"].GetBool() && doc.HasMember("ticket") &&
	    doc["ticket"].IsString()) {
		response.mfaRequired = true;
		response.ticket = doc["ticket"].GetString();
		response.totpSupported = doc.HasMember("totp") && doc["totp"].IsBool() && doc["totp"].GetBool();
		if (response.totpSupported) {
			error.clear();
			return true;
		}
		error = "This account requires WebAuthn; use Fluxer handoff instead.";
		return false;
	}
	error = "Authentication response did not contain a token";
	return false;
}

} // namespace Fluxer
