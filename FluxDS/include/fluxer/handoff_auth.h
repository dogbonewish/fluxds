#ifndef HANDOFF_AUTH_H
#define HANDOFF_AUTH_H

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>

namespace Fluxer {

enum class HandoffAuthState { IDLE, CONNECTING, WAITING_FOR_APPROVAL, COMPLETED, FAILED, CANCELLED };

class HandoffAuth {
  public:
	static HandoffAuth &getInstance();

	bool start();
	void cancel();
	void poll();

	HandoffAuthState getState() const { return state.load(); }
	std::string getHandoffCode() const;

	void setOnStateChange(std::function<void(HandoffAuthState, const std::string &)> callback);
	void setOnTokenReceived(std::function<void(const std::string &)> callback);

  private:
	HandoffAuth();
	void setState(HandoffAuthState newState, const std::string &info);
	void requestStatus();

	std::atomic<HandoffAuthState> state;
	std::string code;
	std::string pollSecret;
	uint64_t lastPoll;
	int consecutivePollFailures;
	bool requestPending;
	uint32_t generation;
	mutable std::mutex mutex;

	std::function<void(HandoffAuthState, const std::string &)> onStateChange;
	std::function<void(const std::string &)> onTokenReceived;
};

} // namespace Fluxer

#endif
