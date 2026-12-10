#ifndef WEBRTC_AUDIO_H
#define WEBRTC_AUDIO_H

#include <cstddef>
#include <cstdint>
#include <vector>

namespace Fluxer {

class VoiceRx {
  public:
	~VoiceRx();
	bool start();
	void stop();
	void pushOpus(uint32_t ssrc, const uint8_t *data, size_t len);
	bool hearing() const { return heard; }

  private:
	struct Dec {
		uint32_t ssrc = 0;
		void *opus = nullptr;
	};

	void *decoderFor(uint32_t ssrc);
	void writePcm(const int16_t *pcm, int frames);

	bool started = false;
	bool heard = false;
	int nextBuf = 0;
	Dec decs[4];
	void *waveBufs = nullptr;
	int16_t *pcm[6] = {};
	int16_t pcmOut[960 * 3 * 2] = {};
};

class VoiceTx {
  public:
	~VoiceTx();
	bool start();
	void stop();
	int pullOpus(uint8_t *out, int max);
	bool sending() const { return started; }
	int queued() const { return int(pending.size()); }

  private:
	void drainMic();

	bool started = false;
	void *opus = nullptr;
	uint8_t *micBuf = nullptr;
	uint32_t micBytes = 0;
	uint32_t lastOff = 0;
	std::vector<int16_t> pending;
	int16_t stereo[960 * 2] = {};
};

} // namespace Fluxer

#endif
