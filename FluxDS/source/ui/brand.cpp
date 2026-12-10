#include "ui/brand.h"
#include "log.h"
#include "ui/image_manager.h"
#include <3ds.h>
#include <citro2d.h>
#include <cmath>
#include <cstring>
#include <malloc.h>
#include <mutex>

namespace UI {
namespace Brand {

static std::mutex micMu;
static bool micClaimed = false;
static bool micOn = false;
static uint8_t *micBuf = nullptr;
static uint32_t micBytes = 0;
static uint32_t lastOff = 0;
static float level = 0.0f;
static float yaw = 0.0f;
static float bounceT = 0.0f;

static const uint32_t kMicCap = 0x4000;
static const float kPi = 3.14159265f;
static const float kBouncePeriod = 1.15f;

static void stopMicLocked() {
	if (!micOn) {
		return;
	}
	MICU_StopSampling();
	micExit();
	if (micBuf) {
		free(micBuf);
		micBuf = nullptr;
	}
	micOn = false;
	level = 0.0f;
}

void releaseMic() {
	std::lock_guard<std::mutex> lock(micMu);
	if (micClaimed) {
		return;
	}
	stopMicLocked();
}

void claimMic() {
	std::lock_guard<std::mutex> lock(micMu);
	stopMicLocked();
	micClaimed = true;
}

void releaseMicClaim() {
	std::lock_guard<std::mutex> lock(micMu);
	micClaimed = false;
}

static void startMic() {
	if (micOn) {
		return;
	}
	micBuf = static_cast<uint8_t *>(memalign(0x1000, kMicCap));
	if (!micBuf) {
		return;
	}
	std::memset(micBuf, 0, kMicCap);
	if (micInit(micBuf, kMicCap) != 0) {
		free(micBuf);
		micBuf = nullptr;
		return;
	}
	MICU_SetPower(true);
	MICU_SetGain(5);
	micBytes = micGetSampleDataSize();
	if (micBytes < 0x800 || micBytes >= kMicCap) {
		micExit();
		free(micBuf);
		micBuf = nullptr;
		return;
	}
	if (MICU_StartSampling(MICU_ENCODING_PCM16_SIGNED, MICU_SAMPLE_RATE_32730, 0, micBytes, true) != 0) {
		micExit();
		free(micBuf);
		micBuf = nullptr;
		return;
	}
	lastOff = micGetLastSampleOffset() % micBytes;
	micOn = true;
}

void tick() {
	Logger::vfpSanitize();
	bounceT += 1.0f / 60.0f;
	std::lock_guard<std::mutex> lock(micMu);
	if (micClaimed) {
		level *= 0.92f;
		return;
	}
	startMic();
	if (!micOn || !micBuf || micBytes == 0) {
		level *= 0.92f;
		return;
	}
	uint32_t now = micGetLastSampleOffset() % micBytes;
	now &= ~1u;
	uint32_t from = lastOff & ~1u;
	lastOff = now;
	if (now == from) {
		level *= 0.92f;
		return;
	}
	auto energy = [&](uint32_t a, uint32_t b) {
		if (b <= a) {
			return 0;
		}
		const int16_t *p = reinterpret_cast<const int16_t *>(micBuf + a);
		const int n = int((b - a) / 2);
		int64_t acc = 0;
		for (int i = 0; i < n; i++) {
			int s = p[i];
			if (s < 0) {
				s = -s;
			}
			acc += s;
		}
		return n > 0 ? int(acc / n) : 0;
	};
	int e = 0;
	if (now > from) {
		e = energy(from, now);
	} else {
		e = energy(from, micBytes) + energy(0, now);
	}
	float inst = float(e) / 4000.0f;
	if (inst > 1.0f) {
		inst = 1.0f;
	}
	if (inst > level) {
		level = inst;
	} else {
		level = level * 0.85f + inst * 0.15f;
	}
}

float micLevel() { return level; }

void drawMark(float x, float y, float size) {
	Logger::vfpSanitize();
	yaw += 0.010f + level * 0.20f;
	float u = bounceT / kBouncePeriod;
	u = u - std::floor(u);
	const float wave = 0.5f - 0.5f * std::cos(u * 2.0f * kPi);
	y += 3.0f - 10.0f * wave;

	const float squash = 0.62f + 0.38f * std::fabs(std::cos(yaw));
	const float s = size * (1.0f + 0.06f * level);

	C3D_Tex *tex = ImageManager::getInstance().getLocalImage("romfs:/fluxer.png", true);
	if (!tex) {
		C2D_DrawCircleSolid(x, y, 0.5f, s * 0.5f, C2D_Color32(70, 65, 217, 255));
		return;
	}
	ImageManager::ImageInfo info = ImageManager::getInstance().getImageInfo("romfs:/fluxer.png");
	if (info.originalW <= 0) {
		C2D_DrawCircleSolid(x, y, 0.5f, s * 0.5f, C2D_Color32(70, 65, 217, 255));
		return;
	}
	const float uMax = (float)info.originalW / tex->width;
	const float vMax = (float)info.originalH / tex->height;
	Tex3DS_SubTexture sub;
	sub.width = (u16)info.originalW;
	sub.height = (u16)info.originalH;
	sub.left = 0.0f;
	sub.top = 0.0f;
	sub.right = uMax;
	sub.bottom = vMax;
	C2D_Image img = {tex, &sub};
	const float sc = s / (float)info.originalH;
	C2D_DrawImageAtRotated(img, x, y, 0.5f, -kPi / 2.0f, nullptr, sc, sc * squash);
}

} // namespace Brand
} // namespace UI
