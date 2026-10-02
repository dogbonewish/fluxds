#include "ui/login_screen.h"
#include "config.h"
#include "core/i18n.h"
#include "fluxer/fluxer_client.h"
#include "log.h"
#include "ui/image_manager.h"
#include "utils/file_utils.h"
#include "utils/string_utils.h"
#include <3ds.h>
#include <cmath>
#include <cstdio>

namespace UI {

LoginScreen::LoginScreen() : handoffCodeReady(false), loadingAngle(0.0f), animTimer(0.0f) {
	statusMessage = Core::I18n::getInstance().get("login.status.initializing");
}

LoginScreen::~LoginScreen() {}

void LoginScreen::onEnter() {
	Logger::log("[LoginScreen] Entered");

	checkTokenFile();

	Fluxer::HandoffAuth::getInstance().setOnStateChange(
	    [this](Fluxer::HandoffAuthState state, const std::string &info) { onStateChange(state, info); });

	Fluxer::HandoffAuth::getInstance().setOnTokenReceived([this](const std::string &token) { onTokenReceived(token); });

	bool hasToken = !Config::getInstance().getToken().empty();
	auto type = ScreenManager::getInstance().getCurrentType();

	bool isAlreadyConnected = Fluxer::FluxerClient::getInstance().getState() == Fluxer::ConnectionState::READY;

	if (type == ScreenType::ADD_ACCOUNT) {
		startHandoffLogin();
	} else if (!hasToken && !isAlreadyConnected) {
		startHandoffLogin();
	}

	if (type == ScreenType::ADD_ACCOUNT &&
	    Fluxer::FluxerClient::getInstance().getState() == Fluxer::ConnectionState::READY) {
		ignoreInitialConnection = true;
	} else {
		ignoreInitialConnection = false;
	}
}

void LoginScreen::onExit() {
	Logger::log("[LoginScreen] Exited");
	Fluxer::HandoffAuth::getInstance().setOnStateChange(nullptr);
	Fluxer::HandoffAuth::getInstance().setOnTokenReceived(nullptr);
	Fluxer::HandoffAuth::getInstance().cancel();
}

void LoginScreen::update() {
	u32 kDown = hidKeysDown();

	if (kDown & KEY_TOUCH) {
		touchPosition touch;
		hidTouchRead(&touch);
		if (touch.px < 35 && touch.py < 35) {
			ScreenManager::getInstance().pushScreen(ScreenType::SETTINGS);
			return;
		}
	}

	Fluxer::HandoffAuth::getInstance().poll();

	Fluxer::FluxerClient &client = Fluxer::FluxerClient::getInstance();

	if (client.getState() == Fluxer::ConnectionState::READY) {
		if (!ignoreInitialConnection) {
			ScreenManager::getInstance().setScreen(ScreenType::GUILD_LIST);
			return;
		}
	} else if (client.getState() != Fluxer::ConnectionState::DISCONNECTED) {
		ignoreInitialConnection = false;
	}

	auto state = client.getState();
	bool isLoading = (state == Fluxer::ConnectionState::CONNECTING || state == Fluxer::ConnectionState::AUTHENTICATING);

	if (isLoading) {
		animTimer += 1.0f / 60.0f;
		if (animTimer >= 1.5f) {
			animTimer = 0.0f;
		}

		float t = 0.0f;
		if (animTimer < 1.0f) {
			float x = animTimer;
			const float c1 = 1.0f;
			const float c3 = c1 + 1.0f;

			float xm1 = x - 1.0f;
			t = 1.0f + c3 * pow(xm1, 3.0f) + c1 * pow(xm1, 2.0f);
		} else {
			t = 1.0f;
		}

		loadingAngle = 360.0f * t;
	}

	if (client.wasAuthFailed()) {
		client.clearAuthFailed();
		auto &cfg = Config::getInstance();
		cfg.removeAccount(cfg.getCurrentAccountIndex());
		if (cfg.getToken().empty()) {
			startHandoffLogin();
		}
		return;
	}

	bool shouldAutoConnect =
	    !Config::getInstance().getToken().empty() &&
	    (Fluxer::HandoffAuth::getInstance().getState() != Fluxer::HandoffAuthState::CONNECTING &&
	     Fluxer::HandoffAuth::getInstance().getState() != Fluxer::HandoffAuthState::WAITING_FOR_APPROVAL);
	auto screenType = ScreenManager::getInstance().getCurrentType();

	if (screenType == ScreenType::ADD_ACCOUNT) {
		shouldAutoConnect = false;
	}

	if ((screenType == ScreenType::LOGIN || screenType == ScreenType::ADD_ACCOUNT) && shouldAutoConnect) {
		if (client.getState() == Fluxer::ConnectionState::DISCONNECTED) {
			client.connect(Config::getInstance().getToken());
		}

		statusMessage = Fluxer::FluxerClient::getInstance().getStatusMessage();

		if (screenType == ScreenType::LOGIN) {
			return;
		}
	}

	auto handoffState = Fluxer::HandoffAuth::getInstance().getState();
	if ((kDown & KEY_Y) &&
	    (handoffState == Fluxer::HandoffAuthState::FAILED || handoffState == Fluxer::HandoffAuthState::CANCELLED ||
	     handoffState == Fluxer::HandoffAuthState::WAITING_FOR_APPROVAL ||
	     handoffState == Fluxer::HandoffAuthState::IDLE)) {
		startHandoffLogin();
	}

	if ((kDown & KEY_B) && ScreenManager::getInstance().getCurrentType() == ScreenType::ADD_ACCOUNT) {
		if (Fluxer::FluxerClient::getInstance().getState() == Fluxer::ConnectionState::READY) {
			ScreenManager::getInstance().setScreen(ScreenType::GUILD_LIST);
			return;
		}
	}
}

void LoginScreen::drawLoadingSpinner(float centerX, float centerY, float radius) {
	const int segments = 12;

	for (int i = 0; i < segments; i++) {
		float angle = (loadingAngle + i * (360.0f / segments)) * M_PI / 180.0f;
		float alpha = 1.0f - (float)i / segments;

		float x = centerX + cos(angle) * radius;
		float y = centerY + sin(angle) * radius;

		u8 a = (u8)(alpha * 255);
		C2D_DrawCircleSolid(x, y, 0.0f, 4.0f, C2D_Color32(0x5A, 0x65, 0xEA, a));
	}
}

void LoginScreen::renderTop(C3D_RenderTarget *target) {
	C2D_TargetClear(target, ScreenManager::colorBackgroundDark());
	C2D_SceneBegin(target);

	Fluxer::FluxerClient &client = Fluxer::FluxerClient::getInstance();
	auto state = client.getState();
	bool isLoading = (state == Fluxer::ConnectionState::CONNECTING || state == Fluxer::ConnectionState::AUTHENTICATING);

	float centerX = TOP_SCREEN_WIDTH / 2.0f;
	float centerY = TOP_SCREEN_HEIGHT / 2.0f;

	if (isLoading) {
		C3D_Tex *fluxerTex = UI::ImageManager::getInstance().getLocalImage("romfs:/fluxer.png", true);
		if (fluxerTex) {
			UI::ImageManager::ImageInfo info = UI::ImageManager::getInstance().getImageInfo("romfs:/fluxer.png");
			Tex3DS_SubTexture subtex;
			subtex.width = (u16)info.originalW;
			subtex.height = (u16)info.originalH;
			subtex.left = 0.0f;
			subtex.top = 0.0f;
			subtex.right = (float)info.originalW / fluxerTex->width;
			subtex.bottom = (float)info.originalH / fluxerTex->height;
			C2D_Image img = {fluxerTex, &subtex};
			float maxSpinnerSize = 90.0f;
			float scale = 1.0f;
			if (info.originalW > 0 && info.originalH > 0) {
				float scaleW = maxSpinnerSize / (float)info.originalW;
				float scaleH = maxSpinnerSize / (float)info.originalH;
				scale = (scaleW < scaleH) ? scaleW : scaleH;
			}
			float rad = (loadingAngle - 90.0f) * M_PI / 180.0f;
			C2D_DrawImageAtRotated(img, centerX, centerY, 0.6f, rad, nullptr, scale, scale);
		} else {
			drawLoadingSpinner(centerX, centerY, 20.0f);
		}

		std::string status = Fluxer::FluxerClient::getInstance().getStatusMessage();
		if (status.empty()) {
			status = Core::I18n::getInstance().get("login.status.authenticating");
		}
		drawCenteredText(centerY + 60.0f, 0.5f, 0.5f, 0.5f, ScreenManager::colorText(), status, TOP_SCREEN_WIDTH);
		return;
	}

	float layoutY = 40.0f;

	float leftX = 30.0f;

	drawText(leftX, layoutY + 45.0f, 0.3f, 0.7f, 0.7f, ScreenManager::colorText(),
	         Core::I18n::getInstance().get("login.welcome"));

	drawRichText(leftX, layoutY + 75.0f, 0.3f, 0.45f, 0.45f, ScreenManager::colorTextMuted(),
	             Core::I18n::getInstance().get("login.excited"));

	float codeX = 285.0f;
	float textY = 65.0f;
	std::string t1 = Core::I18n::getInstance().get("login.handoff_title");
	drawText(codeX - (measureText(t1, 0.5f, 0.5f) / 2.0f), textY, 0.3f, 0.5f, 0.5f, ScreenManager::colorText(), t1);

	drawRoundedRect(codeX - 70.0f, textY + 18.0f, 0.25f, 140.0f, 48.0f, 8.0f, ScreenManager::colorInput());
	if (handoffCodeReady) {
		drawText(codeX - (measureText(handoffCode, 0.75f, 0.75f) / 2.0f), textY + 33.0f, 0.3f, 0.75f, 0.75f,
		         ScreenManager::colorAccent(), handoffCode);
	} else {
		std::string generating = TR("login.generating");
		drawText(codeX - (measureText(generating, 0.4f, 0.4f) / 2.0f), textY + 35.0f, 0.3f, 0.4f, 0.4f,
		         ScreenManager::colorTextMuted(), generating);
	}

	std::string t2 = Core::I18n::getInstance().get("login.handoff_subtitle");
	drawText(codeX - (measureText(t2, 0.3f, 0.3f) / 2.0f), textY + 75.0f, 0.3f, 0.3f, 0.3f,
	         ScreenManager::colorTextMuted(), t2);
	const std::string handoffUrl = "web.fluxer.app/login?desktop_handoff=1";
	drawText(codeX - (measureText(handoffUrl, 0.3f, 0.3f) / 2.0f), textY + 88.0f, 0.3f, 0.3f, 0.3f,
	         ScreenManager::colorAccent(), handoffUrl);
}

void LoginScreen::renderBottom(C3D_RenderTarget *target) {
	C2D_TargetClear(target, ScreenManager::colorBackgroundDark());
	C2D_SceneBegin(target);

	Fluxer::FluxerClient &client = Fluxer::FluxerClient::getInstance();
	auto state = client.getState();
	bool isLoading = (state == Fluxer::ConnectionState::CONNECTING || state == Fluxer::ConnectionState::AUTHENTICATING);

	if (isLoading) {
		std::string warnText = TR("login.loading.many_servers_warning");
		std::vector<std::string> warnLines;
		std::string::size_type pos = 0, found;
		while ((found = warnText.find('\n', pos)) != std::string::npos) {
			warnLines.push_back(warnText.substr(pos, found - pos));
			pos = found + 1;
		}
		warnLines.push_back(warnText.substr(pos));
		float warnY = BOTTOM_SCREEN_HEIGHT - 10.0f - (float)warnLines.size() * 14.0f;
		for (const auto &line : warnLines) {
			drawCenteredText(warnY, 0.5f, 0.40f, 0.40f, ScreenManager::colorTextMuted(), line, BOTTOM_SCREEN_WIDTH);
			warnY += 14.0f;
		}
	}

	if (!isLoading) {
		drawCenteredText(90.0f, 0.5f, 0.5f, 0.5f, ScreenManager::colorText(), TR("login.waiting_scan"),
		                 BOTTOM_SCREEN_WIDTH);

		if (ScreenManager::getInstance().getCurrentType() == ScreenType::LOGIN) {
			C3D_Tex *settingTex = ImageManager::getInstance().getLocalImage("romfs:/fluxer-icons/setting.png", true);
			if (settingTex) {
				ImageManager::ImageInfo info =
				    ImageManager::getInstance().getImageInfo("romfs:/fluxer-icons/setting.png");
				Tex3DS_SubTexture sub;
				sub.width = (u16)info.originalW;
				sub.height = (u16)info.originalH;
				sub.left = 0.0f;
				sub.top = 0.0f;
				sub.right = (float)info.originalW / settingTex->width;
				sub.bottom = (float)info.originalH / settingTex->height;
				C2D_Image img = {settingTex, &sub};
				float iconSize = 20.0f;
				float scale = iconSize / info.originalW;
				C2D_DrawImageAt(img, 8, 8, 0.5f, nullptr, scale, scale);
			}
		}

		drawCenteredText(BOTTOM_SCREEN_HEIGHT - 50.0f, 0.5f, 0.35f, 0.35f, ScreenManager::colorTextMuted(),
		                 "\uE003: " + TR("login.handoff.refresh"), BOTTOM_SCREEN_WIDTH);
		drawCenteredText(BOTTOM_SCREEN_HEIGHT - 35.0f, 0.5f, 0.4f, 0.4f, ScreenManager::colorError(), statusMessage,
		                 BOTTOM_SCREEN_WIDTH);
	}
}

void LoginScreen::checkTokenFile() {
	std::string tokenPath = std::string(CONFIG_DIR_PATH) + "/token.txt";
	auto buffer = Utils::File::readFile(tokenPath);
	if (buffer.empty()) {
		return;
	}

	std::string fileToken = Utils::String::trim(std::string(buffer.data()));

	if (!fileToken.empty()) {
		Logger::log("[LoginScreen] Found token.txt, using manual token");
		Config::getInstance().addAccount(Core::I18n::getInstance().get("login.account_name"), fileToken);
		Fluxer::FluxerClient::getInstance().logout();
		ScreenManager::getInstance().clearCaches();
		ScreenManager::getInstance().resetSelection();
	}

	remove(tokenPath.c_str());
}

void LoginScreen::startHandoffLogin() {
	Logger::log("[LoginScreen] Starting handoff login");
	statusMessage = Core::I18n::getInstance().get("login.status.requesting_handoff");
	handoffCodeReady = false;
	handoffCode = "";

	auto &handoff = Fluxer::HandoffAuth::getInstance();
	auto st = handoff.getState();
	if (st == Fluxer::HandoffAuthState::CONNECTING || st == Fluxer::HandoffAuthState::WAITING_FOR_APPROVAL) {
		handoff.cancel();
	}

	bool started = handoff.start();
	if (!started) {
		statusMessage = Core::I18n::getInstance().get("login.status.failed_auth");
	}
}

void LoginScreen::onStateChange(Fluxer::HandoffAuthState state, const std::string &info) {
	statusMessage = info;

	if (state == Fluxer::HandoffAuthState::FAILED) {
		statusMessage = Core::I18n::getInstance().get("login.status.failed") + ": " + info;
		handoffCodeReady = false;
	} else if (state == Fluxer::HandoffAuthState::CANCELLED) {
		statusMessage = Core::I18n::getInstance().get("common.cancel");
	}

	std::string code = Fluxer::HandoffAuth::getInstance().getHandoffCode();
	if (!code.empty() && code != handoffCode) {
		handoffCode = code;
		handoffCodeReady = true;
	}
}

void LoginScreen::onTokenReceived(const std::string &token) {
	if (token.empty()) {
		statusMessage = Core::I18n::getInstance().get("login.status.failed");
		handoffCodeReady = false;
		return;
	}
	onLoginSuccess(token);
}

void LoginScreen::onLoginSuccess(const std::string &token) {
	Config::getInstance().addAccount(Core::I18n::getInstance().get("login.account_name"), token);

	auto &client = Fluxer::FluxerClient::getInstance();
	client.logout();

	ScreenManager::getInstance().clearCaches();
	ScreenManager::getInstance().resetSelection();

	client.connect(token);
	statusMessage = TR("common.loading");

	ignoreInitialConnection = false;

	handoffCodeReady = false;
}

} // namespace UI
