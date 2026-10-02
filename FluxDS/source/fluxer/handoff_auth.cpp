#include "fluxer/handoff_auth.h"
#include "core/i18n.h"
#include "fluxer/endpoints.h"
#include "log.h"
#include "network/network_manager.h"
#include <3ds.h>
#include <rapidjson/document.h>
#include <rapidjson/stringbuffer.h>
#include <rapidjson/writer.h>

namespace Fluxer {

HandoffAuth &HandoffAuth::getInstance() {
	static HandoffAuth instance;
	return instance;
}

HandoffAuth::HandoffAuth()
    : state(HandoffAuthState::IDLE), lastPoll(0), consecutivePollFailures(0), requestPending(false), generation(0) {}

static std::string pollSecretBody(const std::string &secret) {
	rapidjson::StringBuffer buffer;
	rapidjson::Writer<rapidjson::StringBuffer> writer(buffer);
	writer.StartObject();
	writer.Key("poll_secret");
	writer.String(secret.c_str());
	writer.EndObject();
	return buffer.GetString();
}

bool HandoffAuth::start() {
	const auto current = state.load();
	if (current == HandoffAuthState::CONNECTING || current == HandoffAuthState::WAITING_FOR_APPROVAL) {
		return false;
	}

	uint32_t requestGeneration;
	{
		std::lock_guard<std::mutex> lock(mutex);
		code.clear();
		pollSecret.clear();
		consecutivePollFailures = 0;
		requestPending = true;
		requestGeneration = ++generation;
	}
	setState(HandoffAuthState::CONNECTING, Core::I18n::getInstance().get("login.status.connecting_auth"));

	Network::NetworkManager::getInstance().enqueue(
	    EndpointConfig::getInstance().api("/auth/handoff/initiate"), "POST", "{}",
	    Network::RequestPriority::REALTIME, [this, requestGeneration](const Network::HttpResponse &response) {
		    std::string newCode;
		    std::string newSecret;
		    if (response.success) {
			    rapidjson::Document doc;
			    doc.Parse(response.body.c_str());
			    if (!doc.HasParseError() && doc.IsObject()) {
				    if (doc.HasMember("code") && doc["code"].IsString()) {
					    newCode = doc["code"].GetString();
				    }
				    if (doc.HasMember("poll_secret") && doc["poll_secret"].IsString()) {
					    newSecret = doc["poll_secret"].GetString();
				    }
			    }
		    } else {
			    Logger::log("[Handoff] initiate failed: %ld %s", response.statusCode, response.body.c_str());
		    }
		    {
			    std::lock_guard<std::mutex> lock(mutex);
			    if (requestGeneration != generation) {
				    return;
			    }
			    requestPending = false;
			    code = newCode;
			    pollSecret = newSecret;
		    }
		    if (newCode.empty() || newSecret.empty()) {
			    setState(HandoffAuthState::FAILED, "Could not create a Fluxer handoff code");
			    return;
		    }
		    lastPoll = osGetTime();
		    setState(HandoffAuthState::WAITING_FOR_APPROVAL, "Enter this handoff code in Fluxer");
	    });
	return true;
}

void HandoffAuth::cancel() {
	std::string currentCode;
	std::string currentSecret;
	{
		std::lock_guard<std::mutex> lock(mutex);
		currentCode = code;
		currentSecret = pollSecret;
		code.clear();
		pollSecret.clear();
		requestPending = false;
		++generation;
	}
	if (!currentCode.empty() && !currentSecret.empty()) {
		Network::NetworkManager::getInstance().enqueue(
		    EndpointConfig::getInstance().api("/auth/handoff/" + currentCode), "DELETE", pollSecretBody(currentSecret),
		    Network::RequestPriority::INTERACTIVE, [](const Network::HttpResponse &) {});
	}
	if (state.load() != HandoffAuthState::IDLE && state.load() != HandoffAuthState::COMPLETED) {
		setState(HandoffAuthState::CANCELLED, Core::I18n::getInstance().get("login.status.mobile_cancelled"));
	}
}

void HandoffAuth::poll() {
	if (state.load() != HandoffAuthState::WAITING_FOR_APPROVAL) {
		return;
	}
	const uint64_t now = osGetTime();
	bool pending;
	{
		std::lock_guard<std::mutex> lock(mutex);
		pending = requestPending;
	}
	if (!pending && now - lastPoll >= 1500) {
		lastPoll = now;
		requestStatus();
	}
}

void HandoffAuth::requestStatus() {
	std::string currentCode;
	std::string currentSecret;
	{
		std::lock_guard<std::mutex> lock(mutex);
		if (requestPending || code.empty() || pollSecret.empty()) {
			return;
		}
		requestPending = true;
		currentCode = code;
		currentSecret = pollSecret;
	}

	Network::NetworkManager::getInstance().enqueue(
	    EndpointConfig::getInstance().api("/auth/handoff/" + currentCode + "/status"), "POST",
	    pollSecretBody(currentSecret), Network::RequestPriority::REALTIME,
	    [this, currentCode](const Network::HttpResponse &response) {
		    std::string status;
		    std::string token;
		    if (response.success) {
			    rapidjson::Document doc;
			    doc.Parse(response.body.c_str());
			    if (!doc.HasParseError() && doc.IsObject()) {
				    if (doc.HasMember("status") && doc["status"].IsString()) {
					    status = doc["status"].GetString();
				    }
				    if (doc.HasMember("token") && doc["token"].IsString()) {
					    token = doc["token"].GetString();
				    }
			    }
		    } else {
			    Logger::log("[Handoff] status failed: %ld %s", response.statusCode, response.body.c_str());
		    }
		    {
			    std::lock_guard<std::mutex> lock(mutex);
			    requestPending = false;
			    if (code != currentCode) {
				    return;
			    }
		    }
		    if (status == "completed" && !token.empty()) {
			    {
				    std::lock_guard<std::mutex> lock(mutex);
				    code.clear();
				    pollSecret.clear();
				    consecutivePollFailures = 0;
			    }
			    setState(HandoffAuthState::COMPLETED, Core::I18n::getInstance().get("login.status.auth_completed"));
			    std::function<void(const std::string &)> callback;
			    {
				    std::lock_guard<std::mutex> lock(mutex);
				    callback = onTokenReceived;
			    }
			    if (callback) {
				    callback(token);
			    }
		    } else if (status == "expired") {
			    setState(HandoffAuthState::FAILED, "Handoff code expired");
		    } else if (!response.success) {
			    setState(HandoffAuthState::WAITING_FOR_APPROVAL, "Waiting for approval (retrying check...)");
		    } else {
			    std::lock_guard<std::mutex> lock(mutex);
			    consecutivePollFailures = 0;
		    }
	    });
}

std::string HandoffAuth::getHandoffCode() const {
	std::lock_guard<std::mutex> lock(mutex);
	return code;
}

void HandoffAuth::setOnStateChange(std::function<void(HandoffAuthState, const std::string &)> callback) {
	std::lock_guard<std::mutex> lock(mutex);
	onStateChange = callback;
}

void HandoffAuth::setOnTokenReceived(std::function<void(const std::string &)> callback) {
	std::lock_guard<std::mutex> lock(mutex);
	onTokenReceived = callback;
}

void HandoffAuth::setState(HandoffAuthState newState, const std::string &info) {
	state.store(newState);
	std::function<void(HandoffAuthState, const std::string &)> callback;
	{
		std::lock_guard<std::mutex> lock(mutex);
		callback = onStateChange;
	}
	if (callback) {
		callback(newState, info);
	}
}

} // namespace Fluxer
