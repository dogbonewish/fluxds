#include "ui/voice_screen.h"
#include "core/i18n.h"
#include "fluxer/fluxer_client.h"
#include "log.h"
#include <3ds.h>
#include <cstring>

namespace UI {

static const int kPrevW = 176;
static const int kPrevH = 144;
static const int kPrevP2 = 256;
static const int mortonTable[] = {0,  1,  4,  5,  16, 17, 20, 21, 2,  3,  6,  7,  18, 19, 22, 23,
                                  8,  9,  12, 13, 24, 25, 28, 29, 10, 11, 14, 15, 26, 27, 30, 31,
                                  32, 33, 36, 37, 48, 49, 52, 53, 34, 35, 38, 39, 50, 51, 54, 55,
                                  40, 41, 44, 45, 56, 57, 60, 61, 42, 43, 46, 47, 58, 59, 62, 63};

VoiceScreen::VoiceScreen(const std::string &channelId, const std::string &channelName, const std::string &guildId)
    : channelId(channelId), channelName(channelName), guildId(guildId), selectedIndex(0), scrollOffset(0) {}

VoiceScreen::~VoiceScreen() { destroyPreviewTex(); }

void VoiceScreen::onEnter() {
	Fluxer::FluxerClient::getInstance().syncGuild(guildId);
	ensurePreviewTex();
	refresh();
}

void VoiceScreen::onExit() {
	auto &client = Fluxer::FluxerClient::getInstance();
	if (client.isInVoiceChannel(channelId)) {
		client.leaveVoiceChannel();
	}
}

void VoiceScreen::refresh() { people = Fluxer::FluxerClient::getInstance().getVoiceStatesInChannel(channelId); }

void VoiceScreen::tileRgb565(C3D_Tex &tex, int p2, int w, int h, const uint8_t *rgb) {
	u32 *tiled = static_cast<u32 *>(tex.data);
	const uint16_t *src = reinterpret_cast<const uint16_t *>(rgb);
	for (int y = 0; y < h; y++) {
		for (int x = 0; x < w; x++) {
			const uint16_t pix = src[y * w + x];
			const u8 b = u8(((pix >> 11) & 31) << 3);
			const u8 g = u8(((pix >> 5) & 63) << 2);
			const u8 r = u8((pix & 31) << 3);
			const u32 color = (u32(r) << 24) | (u32(g) << 16) | (u32(b) << 8) | 255u;
			const int tileIdx = ((y >> 3) * (p2 >> 3) + (x >> 3)) * 64;
			tiled[tileIdx + mortonTable[(y & 7) * 8 + (x & 7)]] = color;
		}
	}
	C3D_TexFlush(&tex);
}

void VoiceScreen::ensurePreviewTex() {
	if (previewTexOk) {
		return;
	}
	if (!C3D_TexInit(&previewTex, kPrevP2, kPrevP2, GPU_RGBA8)) {
		return;
	}
	C3D_TexSetFilter(&previewTex, GPU_LINEAR, GPU_LINEAR);
	previewSub.width = kPrevW;
	previewSub.height = kPrevH;
	previewSub.left = 0.0f;
	previewSub.top = 1.0f;
	previewSub.right = float(kPrevW) / float(kPrevP2);
	previewSub.bottom = 1.0f - float(kPrevH) / float(kPrevP2);
	previewTexOk = true;
}

void VoiceScreen::ensureRemoteTex() {
	if (remoteTexOk) {
		return;
	}
	const int p2 = 512;
	if (!C3D_TexInit(&remoteTex, p2, 256, GPU_RGBA8)) {
		return;
	}
	C3D_TexSetFilter(&remoteTex, GPU_LINEAR, GPU_LINEAR);
	remoteSub.width = 320;
	remoteSub.height = 240;
	remoteSub.left = 0.0f;
	remoteSub.top = 1.0f;
	remoteSub.right = 320.0f / float(p2);
	remoteSub.bottom = 1.0f - 240.0f / 256.0f;
	remoteTexOk = true;
}

void VoiceScreen::destroyPreviewTex() {
	if (previewTexOk) {
		C3D_TexDelete(&previewTex);
		previewTexOk = false;
	}
	if (remoteTexOk) {
		C3D_TexDelete(&remoteTex);
		remoteTexOk = false;
	}
	previewFresh = false;
	remoteFresh = false;
}

void VoiceScreen::updatePreview() {
	auto &client = Fluxer::FluxerClient::getInstance();
	const bool joined = client.isInVoiceChannel(channelId);
	if (joined && client.voiceRemoteHasFrame()) {
		ensureRemoteTex();
		int w = 0;
		int h = 0;
		if (remoteTexOk && client.copyVoiceRemote(remoteRgb, int(sizeof(remoteRgb)), w, h) && w == 320 && h == 240) {
			tileRgb565(remoteTex, 512, 320, 240, remoteRgb);
			remoteFresh = true;
		}
	} else {
		remoteFresh = false;
	}
	if (!joined || !client.voiceCameraEnabled()) {
		previewFresh = false;
		return;
	}
	ensurePreviewTex();
	if (!previewTexOk) {
		return;
	}
	int w = 0;
	int h = 0;
	if (!client.copyVoicePreview(previewRgb, int(sizeof(previewRgb)), w, h) || w != kPrevW || h != kPrevH) {
		return;
	}
	tileRgb565(previewTex, kPrevP2, kPrevW, kPrevH, previewRgb);
	previewFresh = true;
}

void VoiceScreen::update() {
	Logger::vfpSanitize();
	refresh();

	u32 kDown = hidKeysDown();
	auto &client = Fluxer::FluxerClient::getInstance();
	const bool joined = client.isInVoiceChannel(channelId);

	if (kDown & KEY_B) {
		ScreenManager::getInstance().returnToPreviousScreen();
		return;
	}

	if (kDown & KEY_A) {
		if (joined) {
			client.leaveVoiceChannel();
		} else {
			client.joinVoiceChannel(guildId, channelId);
		}
	}

	if (joined) {
		if (kDown & KEY_X) {
			client.setVoiceCameraEnabled(!client.voiceCameraEnabled());
		}
		if (kDown & KEY_Y) {
			client.setVoiceCameraInner(!client.voiceCameraInner());
		}
	}

	updatePreview();

	if (people.empty()) {
		selectedIndex = 0;
		scrollOffset = 0;
		return;
	}

	if (kDown & KEY_DOWN) {
		selectedIndex++;
		if (selectedIndex >= (int)people.size()) {
			selectedIndex = 0;
		}
	}
	if (kDown & KEY_UP) {
		selectedIndex--;
		if (selectedIndex < 0) {
			selectedIndex = (int)people.size() - 1;
		}
	}

	const int visible = 8;
	if (selectedIndex < scrollOffset) {
		scrollOffset = selectedIndex;
	}
	if (selectedIndex >= scrollOffset + visible) {
		scrollOffset = selectedIndex - visible + 1;
	}
}

void VoiceScreen::renderTop(C3D_RenderTarget *target) {
	C2D_SceneBegin(target);
	C2D_TargetClear(target, ScreenManager::colorBackground());

	C2D_DrawRectSolid(0, 0, 0.9f, 400.0f, 26.0f, ScreenManager::colorHeaderGlass());
	C2D_DrawRectSolid(0, 25.0f, 0.91f, 400.0f, 1.0f, ScreenManager::colorHeaderBorder());
	drawCenteredRichText(4.0f, 0.95f, 0.52f, 0.52f, ScreenManager::colorText(), channelName, 400.0f);

	auto &client = Fluxer::FluxerClient::getInstance();
	const char *statusKey = "voice.not_joined";
	switch (client.getVoiceMediaState()) {
	case Fluxer::FluxerClient::VoiceMediaState::WaitingServer:
		statusKey = "voice.waiting_server";
		break;
	case Fluxer::FluxerClient::VoiceMediaState::Signaling:
		statusKey = "voice.signaling";
		break;
	case Fluxer::FluxerClient::VoiceMediaState::NeedWebrtc:
		statusKey = "voice.need_webrtc";
		break;
	case Fluxer::FluxerClient::VoiceMediaState::IceChecking:
		statusKey = "voice.ice_checking";
		break;
	case Fluxer::FluxerClient::VoiceMediaState::IceUp:
		statusKey = "voice.ice_up";
		break;
	case Fluxer::FluxerClient::VoiceMediaState::DtlsUp:
		statusKey = "voice.dtls_up";
		break;
	case Fluxer::FluxerClient::VoiceMediaState::Hearing:
		statusKey = "voice.hearing";
		break;
	case Fluxer::FluxerClient::VoiceMediaState::Failed:
		statusKey = "voice.signal_failed";
		break;
	case Fluxer::FluxerClient::VoiceMediaState::Idle:
	default:
		statusKey = client.isInVoiceChannel(channelId) ? "voice.waiting_server" : "voice.not_joined";
		break;
	}

	const bool showRemote = remoteFresh && remoteTexOk;
	const bool showPrev = previewFresh && previewTexOk && client.voiceCameraEnabled();
	if (showRemote) {
		C2D_Image remote = {&remoteTex, &remoteSub};
		C2D_DrawImageAt(remote, 40.0f, 28.0f, 0.45f, nullptr, 1.0f, 212.0f / 240.0f);
		if (showPrev) {
			C2D_Image img = {&previewTex, &previewSub};
			C2D_DrawImageAt(img, 8.0f, 148.0f, 0.55f, nullptr, 88.0f / float(kPrevW), 72.0f / float(kPrevH));
		}
		drawText(8.0f, 28.0f, 0.6f, 0.32f, 0.32f, ScreenManager::colorTextMuted(),
		         Core::I18n::getInstance().get(statusKey));
	} else if (showPrev) {
		C2D_DrawRectSolid(10.0f, 30.0f, 0.4f, float(kPrevW + 4), float(kPrevH + 4), ScreenManager::colorHeaderBorder());
		C2D_Image img = {&previewTex, &previewSub};
		C2D_DrawImageAt(img, 12.0f, 32.0f, 0.5f);
		drawText(200.0f, 40.0f, 0.5f, 0.42f, 0.42f, ScreenManager::colorTextMuted(),
		         Core::I18n::getInstance().get(statusKey));
		const char *camKey = client.voiceCameraInner() ? "voice.cam_inner" : "voice.cam_outer";
		drawText(200.0f, 70.0f, 0.5f, 0.38f, 0.38f, ScreenManager::colorTextMuted(),
		         Core::I18n::getInstance().get(camKey));
		const std::string count =
		    Core::I18n::format(Core::I18n::getInstance().get("voice.people"), std::to_string(people.size()), "");
		drawText(200.0f, 96.0f, 0.5f, 0.38f, 0.38f, ScreenManager::colorTextMuted(), count);
		drawText(200.0f, 122.0f, 0.5f, 0.32f, 0.32f, ScreenManager::colorTextMuted(), client.getVoiceDebug());
	} else {
		drawCenteredText(120.0f, 0.5f, 0.45f, 0.45f, ScreenManager::colorTextMuted(),
		                 Core::I18n::getInstance().get(statusKey), 400.0f);
		const std::string count =
		    Core::I18n::format(Core::I18n::getInstance().get("voice.people"), std::to_string(people.size()), "");
		drawCenteredText(150.0f, 0.5f, 0.42f, 0.42f, ScreenManager::colorTextMuted(), count, 400.0f);
		drawCenteredText(175.0f, 0.5f, 0.35f, 0.35f, ScreenManager::colorTextMuted(), client.getVoiceDebug(), 400.0f);
		if (client.isInVoiceChannel(channelId) && !client.voiceCameraEnabled()) {
			drawCenteredText(198.0f, 0.5f, 0.35f, 0.35f, ScreenManager::colorTextMuted(),
			                 Core::I18n::getInstance().get("voice.cam_off"), 400.0f);
		}
	}
	if (guildId.empty()) {
		drawCenteredText(220.0f, 0.5f, 0.35f, 0.35f, ScreenManager::colorTextMuted(), "no guild id", 400.0f);
	}
}

void VoiceScreen::renderBottom(C3D_RenderTarget *target) {
	C2D_SceneBegin(target);
	C2D_TargetClear(target, ScreenManager::colorBackgroundDark());

	if (people.empty()) {
		drawCenteredText(100.0f, 0.5f, 0.45f, 0.45f, ScreenManager::colorTextMuted(),
		                 Core::I18n::getInstance().get("voice.empty"), 320.0f);
	} else {
		const float rowH = 22.0f;
		const int visible = 8;
		for (int i = 0; i < visible && scrollOffset + i < (int)people.size(); i++) {
			const auto &vs = people[scrollOffset + i];
			float y = 36.0f + i * rowH;
			const bool selected = (scrollOffset + i) == selectedIndex;
			if (selected) {
				drawRoundedRect(8.0f, y, 0.5f, 304.0f, rowH, 4.0f, ScreenManager::colorBackgroundLight());
			}
			std::string label = vs.display_name;
			if (vs.self_mute || vs.mute) {
				label += " [m]";
			}
			if (vs.self_deaf || vs.deaf) {
				label += " [d]";
			}
			if (vs.self_video) {
				label += " [v]";
			}
			drawText(16.0f, y + 4.0f, 0.6f, 0.42f, 0.42f, ScreenManager::colorText(), label);
		}
	}

	C2D_DrawRectSolid(0.0f, 0.0f, 0.8f, 320.0f, 32.0f, ScreenManager::colorBackgroundDark());
	drawText(12.0f, 8.0f, 0.85f, 0.45f, 0.45f, ScreenManager::colorText(),
	         Core::I18n::getInstance().get("voice.title"));

	auto &i18n = Core::I18n::getInstance();
	const bool joined = Fluxer::FluxerClient::getInstance().isInVoiceChannel(channelId);
	std::string hint;
	if (joined) {
		hint = "\uE000: " + i18n.get("voice.leave") + "  \uE002: " + i18n.get("voice.cam") +
		       "  \uE003: " + i18n.get("voice.flip") + "  \uE001: " + i18n.get("common.back");
	} else {
		hint = "\uE000: " + i18n.get("voice.join") + "  \uE001: " + i18n.get("common.back");
	}
	drawCenteredText(240.0f - 20.0f, 0.9f, 0.34f, 0.34f, ScreenManager::colorTextMuted(), hint, 320.0f);
}

} // namespace UI
