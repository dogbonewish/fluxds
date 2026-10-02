#ifndef LOGIN_SCREEN_H
#define LOGIN_SCREEN_H

#include "fluxer/handoff_auth.h"
#include "ui/screen_manager.h"
#include <string>

namespace UI {

class LoginScreen : public Screen {
  public:
	LoginScreen();
	~LoginScreen() override;

	void update() override;
	void renderTop(C3D_RenderTarget *target) override;
	void renderBottom(C3D_RenderTarget *target) override;
	void onEnter() override;
	void onExit() override;

  private:
	std::string statusMessage;
	std::string handoffCode;

	bool handoffCodeReady;

	float loadingAngle;
	float animTimer;
	bool ignoreInitialConnection = false;

	void drawLoadingSpinner(float x, float y, float radius);
	void checkTokenFile();
	void startHandoffLogin();

	void onStateChange(Fluxer::HandoffAuthState state, const std::string &info);
	void onTokenReceived(const std::string &token);
	void onLoginSuccess(const std::string &token);
};

} // namespace UI

#endif // LOGIN_SCREEN_H
