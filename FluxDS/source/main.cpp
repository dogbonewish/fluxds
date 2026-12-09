#include "core/config.h"
#include "core/i18n.h"
#include "fluxer/fluxer_client.h"
#include "log.h"
#include "network/http_client.h"
#include "network/network_manager.h"
#include "ui/image_manager.h"
#include "ui/screen_manager.h"
#include "utils/message_utils.h"
#include <3ds.h>
#include <citro2d.h>
#include <citro3d.h>

#include <malloc.h>

// opus encode + mbedtls on std::thread; libctru default is 32KB
extern "C" {
u32 __stacksize__ = 80 * 1024;
}

static const size_t SOC_SHAREDMEM_SIZE = 0x200000;
static u32 *soc_sharedmem_ptr = NULL;

int main(int argc, char **argv) {
	osSetSpeedupEnable(true);
	gfxInitDefault();

	soc_sharedmem_ptr = (u32 *)memalign(0x1000, SOC_SHAREDMEM_SIZE);
	if (soc_sharedmem_ptr) {
		socInit(soc_sharedmem_ptr, SOC_SHAREDMEM_SIZE);
	}

	C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
	C2D_Init(C2D_DEFAULT_MAX_OBJECTS);
	C2D_Prepare();

	romfsInit();
	psInit();
	sslcInit(0);

	Logger::init();
	Logger::log("FluxDS - Fluxer for 3DS starting...");
	Config::getInstance().load();
	Logger::setFileLoggingEnabled(true);
	Network::NetworkManager::getInstance().init(3, 2);

	Network::HttpClient timeClient;
	timeClient.setTimeout(3);
	Network::HttpResponse resp = timeClient.get("http://detectportal.firefox.com/success.txt", {});
	if (resp.headers.count("Date")) {
		UI::MessageUtils::syncClock(resp.headers["Date"]);
	}

	UI::ImageManager::getInstance().init();
	Fluxer::FluxerClient::getInstance().init();
	UI::ScreenManager::getInstance().init();

	while (aptMainLoop()) {
		hidScanInput();

		UI::ScreenManager::getInstance().update();
		Fluxer::FluxerClient::getInstance().update();

		if (UI::ScreenManager::getInstance().shouldCloseApplication()) {
			break;
		}

		UI::ScreenManager::getInstance().render();
	}

	gspWaitForVBlank();
	gspWaitForVBlank();

	UI::ScreenManager::getInstance().shutdown();
	UI::ImageManager::getInstance().shutdown();
	Fluxer::FluxerClient::getInstance().shutdown();
	Network::NetworkManager::getInstance().shutdown();
	sslcExit();
	psExit();
	romfsExit();
	C2D_Fini();
	C3D_Fini();
	gfxExit();

	if (soc_sharedmem_ptr) {
		socExit();
		free(soc_sharedmem_ptr);
	}

	return 0;
}
