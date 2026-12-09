#include "fluxer/webrtc_audio.h"
#include "log.h"
#include "ui/brand.h"
#include <3ds.h>
#include <cstring>
#include <malloc.h>
#include <opus/opus.h>

namespace Fluxer {

static const int kRate = 48000;
static const int kCh = 2;
static const int kBufFrames = 960;
static const int kBufs = 6;

VoiceRx::~VoiceRx() { stop(); }

bool VoiceRx::start() {
	if (started) {
		return true;
	}
	if (ndspInit() != 0) {
		Logger::log("[Voice] ndsp init failed");
		return false;
	}
	ndspSetOutputMode(NDSP_OUTPUT_STEREO);
	ndspChnReset(0);
	ndspChnSetInterp(0, NDSP_INTERP_LINEAR);
	ndspChnSetRate(0, float(kRate));
	Logger::vfpSanitize();
	ndspChnSetFormat(0, NDSP_FORMAT_STEREO_PCM16);
	float mix[12] = {};
	mix[0] = 1.f;
	mix[1] = 1.f;
	ndspChnSetMix(0, mix);

	auto *wb = new ndspWaveBuf[kBufs];
	std::memset(wb, 0, sizeof(ndspWaveBuf) * kBufs);
	for (int i = 0; i < kBufs; i++) {
		pcm[i] = static_cast<int16_t *>(linearAlloc(kBufFrames * kCh * sizeof(int16_t)));
		if (!pcm[i]) {
			for (int j = 0; j < i; j++) {
				linearFree(pcm[j]);
				pcm[j] = nullptr;
			}
			delete[] wb;
			ndspExit();
			Logger::log("[Voice] audio alloc failed");
			return false;
		}
		std::memset(pcm[i], 0, kBufFrames * kCh * sizeof(int16_t));
		wb[i].data_vaddr = pcm[i];
		wb[i].nsamples = kBufFrames;
		wb[i].looping = false;
		wb[i].status = NDSP_WBUF_DONE;
	}
	waveBufs = wb;
	nextBuf = 0;
	started = true;
	Logger::log("[Voice] audio ndsp 48k stereo");
	return true;
}

void VoiceRx::stop() {
	if (!started) {
		return;
	}
	ndspChnWaveBufClear(0);
	for (auto &d : decs) {
		if (d.opus) {
			opus_decoder_destroy(static_cast<OpusDecoder *>(d.opus));
			d.opus = nullptr;
		}
		d.ssrc = 0;
	}
	if (waveBufs) {
		delete[] static_cast<ndspWaveBuf *>(waveBufs);
		waveBufs = nullptr;
	}
	for (int i = 0; i < kBufs; i++) {
		if (pcm[i]) {
			linearFree(pcm[i]);
			pcm[i] = nullptr;
		}
	}
	ndspExit();
	started = false;
	heard = false;
}

void *VoiceRx::decoderFor(uint32_t ssrc) {
	for (auto &d : decs) {
		if (d.opus && d.ssrc == ssrc) {
			return d.opus;
		}
	}
	for (auto &d : decs) {
		if (!d.opus) {
			int err = 0;
			OpusDecoder *dec = opus_decoder_create(kRate, kCh, &err);
			if (!dec || err != OPUS_OK) {
				Logger::log("[Voice] opus create %d", err);
				return nullptr;
			}
			d.ssrc = ssrc;
			d.opus = dec;
			return dec;
		}
	}
	if (decs[0].opus) {
		opus_decoder_destroy(static_cast<OpusDecoder *>(decs[0].opus));
	}
	int err = 0;
	OpusDecoder *dec = opus_decoder_create(kRate, kCh, &err);
	if (!dec || err != OPUS_OK) {
		decs[0].opus = nullptr;
		return nullptr;
	}
	decs[0].ssrc = ssrc;
	decs[0].opus = dec;
	return dec;
}

void VoiceRx::writePcm(const int16_t *src, int frames) {
	auto *wb = static_cast<ndspWaveBuf *>(waveBufs);
	int queued = 0;
	for (int i = 0; i < kBufs; i++) {
		if (wb[i].status != NDSP_WBUF_DONE && wb[i].status != NDSP_WBUF_FREE) {
			queued++;
		}
	}
	if (queued >= 3) {
		ndspChnWaveBufClear(0);
		for (int i = 0; i < kBufs; i++) {
			wb[i].status = NDSP_WBUF_DONE;
		}
		nextBuf = 0;
	}
	int off = 0;
	while (off < frames) {
		ndspWaveBuf &b = wb[nextBuf];
		if (b.status != NDSP_WBUF_DONE && b.status != NDSP_WBUF_FREE) {
			return;
		}
		const int take = frames - off < kBufFrames ? frames - off : kBufFrames;
		std::memcpy(pcm[nextBuf], src + off * kCh, size_t(take * kCh * int(sizeof(int16_t))));
		if (take < kBufFrames) {
			std::memset(pcm[nextBuf] + take * kCh, 0, size_t((kBufFrames - take) * kCh * int(sizeof(int16_t))));
		}
		b.nsamples = take;
		DSP_FlushDataCache(pcm[nextBuf], kBufFrames * kCh * sizeof(int16_t));
		ndspChnWaveBufAdd(0, &b);
		nextBuf = (nextBuf + 1) % kBufs;
		off += take;
	}
}

void VoiceRx::pushOpus(uint32_t ssrc, const uint8_t *data, size_t len) {
	if (!started || !data || len == 0) {
		return;
	}
	auto *dec = static_cast<OpusDecoder *>(decoderFor(ssrc));
	if (!dec) {
		return;
	}
	Logger::vfpSanitize();
	const int frames = opus_decode(dec, data, int(len), pcmOut, kBufFrames * 3, 0);
	Logger::vfpSanitize();
	if (frames < 0) {
		static int fails = 0;
		if (fails < 3) {
			fails++;
			Logger::log("[Voice] opus decode %d n=%u", frames, (unsigned)len);
		}
		return;
	}
	if (!heard) {
		heard = true;
		Logger::log("[Voice] opus %d samples ssrc=%u", frames, (unsigned)ssrc);
	}
	writePcm(pcmOut, frames);
}

static const uint32_t kMicBytes = 0x8000;
static const int kNeedIn = 655;

VoiceTx::~VoiceTx() { stop(); }

bool VoiceTx::start() {
	if (started) {
		return true;
	}
	UI::Brand::claimMic();
	int err = 0;
	OpusEncoder *enc = opus_encoder_create(kRate, kCh, OPUS_APPLICATION_VOIP, &err);
	if (!enc || err != OPUS_OK) {
		Logger::log("[Voice] opus enc %d", err);
		UI::Brand::releaseMicClaim();
		return false;
	}
	opus_encoder_ctl(enc, OPUS_SET_BITRATE(32000));
	opus_encoder_ctl(enc, OPUS_SET_COMPLEXITY(0));
	opus_encoder_ctl(enc, OPUS_SET_DTX(0));
	opus_encoder_ctl(enc, OPUS_SET_SIGNAL(OPUS_SIGNAL_VOICE));
	micBuf = static_cast<uint8_t *>(memalign(0x1000, kMicBytes));
	if (!micBuf) {
		opus_encoder_destroy(enc);
		UI::Brand::releaseMicClaim();
		return false;
	}
	std::memset(micBuf, 0, kMicBytes);
	if (micInit(micBuf, kMicBytes) != 0) {
		Logger::log("[Voice] mic init failed");
		free(micBuf);
		micBuf = nullptr;
		opus_encoder_destroy(enc);
		UI::Brand::releaseMicClaim();
		return false;
	}
	MICU_SetPower(true);
	MICU_SetGain(5);
	MICU_SetClamp(false);
	micBytes = micGetSampleDataSize();
	if (micBytes < 0x1000 || micBytes >= kMicBytes) {
		Logger::log("[Voice] mic buf %u", (unsigned)micBytes);
		micExit();
		free(micBuf);
		micBuf = nullptr;
		opus_encoder_destroy(enc);
		UI::Brand::releaseMicClaim();
		return false;
	}
	const Result start = MICU_StartSampling(MICU_ENCODING_PCM16_SIGNED, MICU_SAMPLE_RATE_32730, 0, micBytes, true);
	if (start != 0) {
		Logger::log("[Voice] mic start %08lx", (unsigned long)start);
		micExit();
		free(micBuf);
		micBuf = nullptr;
		opus_encoder_destroy(enc);
		UI::Brand::releaseMicClaim();
		return false;
	}
	opus = enc;
	lastOff = micGetLastSampleOffset() % micBytes;
	pending.clear();
	started = true;
	Logger::log("[Voice] mic 32730 -> opus 48k size=%u", (unsigned)micBytes);
	return true;
}

void VoiceTx::stop() {
	if (!started) {
		return;
	}
	MICU_StopSampling();
	micExit();
	if (opus) {
		opus_encoder_destroy(static_cast<OpusEncoder *>(opus));
		opus = nullptr;
	}
	if (micBuf) {
		free(micBuf);
		micBuf = nullptr;
	}
	pending.clear();
	started = false;
	UI::Brand::releaseMicClaim();
}

void VoiceTx::drainMic() {
	if (!micBuf) {
		return;
	}
	if (micBytes == 0) {
		return;
	}
	uint32_t now = micGetLastSampleOffset() % micBytes;
	now &= ~1u;
	uint32_t from = lastOff & ~1u;
	if (now == from) {
		return;
	}
	auto append = [&](uint32_t a, uint32_t b) {
		if (b <= a) {
			return;
		}
		const int16_t *p = reinterpret_cast<const int16_t *>(micBuf + a);
		pending.insert(pending.end(), p, p + ((b - a) / 2));
	};
	if (now > from) {
		append(from, now);
	} else {
		append(from, micBytes);
		append(0, now);
	}
	if (pending.size() > 4000) {
		pending.erase(pending.begin(), pending.begin() + int(pending.size() - 2000));
	}
	lastOff = now;
}

int VoiceTx::pullOpus(uint8_t *out, int max) {
	if (!started || !opus || !out || max < 8) {
		return 0;
	}
	drainMic();
	if (int(pending.size()) < kNeedIn + 1) {
		return 0;
	}
	for (int i = 0; i < kBufFrames; i++) {
		const int pos = i * 32730;
		const int j = pos / kRate;
		const int frac = pos % kRate;
		const int32_t a = pending[j];
		const int32_t b = pending[j + 1];
		const int16_t s = int16_t(a + int32_t((int64_t(b - a) * frac) / kRate));
		stereo[i * 2] = s;
		stereo[i * 2 + 1] = s;
	}
	pending.erase(pending.begin(), pending.begin() + kNeedIn);
	int peak = 1;
	int64_t absAcc = 0;
	for (int i = 0; i < kBufFrames; i++) {
		int a = stereo[i * 2];
		if (a < 0) {
			a = -a;
		}
		absAcc += a;
		if (a > peak) {
			peak = a;
		}
	}
	static int env = 400;
	env = (env * 7 + peak) / 8;
	int g = 1 << 8;
	if (peak >= 60 && absAcc > 80 * kBufFrames) {
		g = (18000 << 8) / (env > 1 ? env : 1);
		if (g < (6 << 8)) {
			g = 6 << 8;
		}
		if (g > (64 << 8)) {
			g = 64 << 8;
		}
	}
	for (int i = 0; i < kBufFrames; i++) {
		int32_t v = (int32_t(stereo[i * 2]) * g) >> 8;
		if (v > 32767) {
			v = 32767;
		}
		if (v < -32768) {
			v = -32768;
		}
		stereo[i * 2] = int16_t(v);
		stereo[i * 2 + 1] = int16_t(v);
	}
	Logger::vfpSanitize();
	const int n = opus_encode(static_cast<OpusEncoder *>(opus), stereo, kBufFrames, out, max);
	Logger::vfpSanitize();
	return n > 0 ? n : 0;
}

} // namespace Fluxer
