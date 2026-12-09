#ifndef VOICE_SCREEN_H
#define VOICE_SCREEN_H

#include "fluxer/types.h"
#include "ui/screen_manager.h"
#include <cstdint>
#include <string>
#include <vector>

namespace UI {

class VoiceScreen : public Screen {
  public:
	VoiceScreen(const std::string &channelId, const std::string &channelName, const std::string &guildId);
	~VoiceScreen() override;

	void update() override;
	void renderTop(C3D_RenderTarget *target) override;
	void renderBottom(C3D_RenderTarget *target) override;
	void onEnter() override;
	void onExit() override;

  private:
	void refresh();
	void ensurePreviewTex();
	void ensureRemoteTex();
	void updatePreview();
	void destroyPreviewTex();
	void tileRgb565(C3D_Tex &tex, int p2, int w, int h, const uint8_t *rgb);

	std::string channelId;
	std::string channelName;
	std::string guildId;
	std::vector<Fluxer::VoiceState> people;
	int selectedIndex;
	int scrollOffset;
	C3D_Tex previewTex{};
	Tex3DS_SubTexture previewSub{};
	bool previewTexOk = false;
	bool previewFresh = false;
	uint8_t previewRgb[176 * 144 * 2]{};
	C3D_Tex remoteTex{};
	Tex3DS_SubTexture remoteSub{};
	bool remoteTexOk = false;
	bool remoteFresh = false;
	uint8_t remoteRgb[320 * 240 * 2]{};
};

} // namespace UI

#endif
