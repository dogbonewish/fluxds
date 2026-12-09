#include "fluxer/webrtc_video.h"
#include "fluxer/webrtc_h264.h"
#include "log.h"
#include <3ds.h>
#include <cstring>
#include <malloc.h>

#define H264E_SVC_API 0
#define H264E_MAX_THREADS 0
#include "minih264e.h"

namespace Fluxer {

static const int kW = 176;
static const int kH = 144;
static const uint32_t kRgbBytes = uint32_t(kW * kH * 2);

VoiceCam::~VoiceCam() { stop(); }

bool VoiceCam::initEncoder() {
	if (enc && scratch && yuv) {
		return true;
	}
	H264E_create_param_t p;
	std::memset(&p, 0, sizeof(p));
	p.width = kW;
	p.height = kH;
	p.gop = 10;
	p.const_input_flag = 1;
	p.enableNEON = 0;
	int persist = 0;
	int scratchSz = 0;
	if (H264E_sizeof(&p, &persist, &scratchSz) != H264E_STATUS_SUCCESS || persist <= 0 || scratchSz <= 0) {
		Logger::log("[Voice] h264 sizeof fail");
		return false;
	}
	enc = memalign(64, size_t(persist));
	scratch = memalign(64, size_t(scratchSz));
	yuv = static_cast<uint8_t *>(memalign(64, size_t(kW * kH * 3 / 2)));
	if (!enc || !scratch || !yuv) {
		Logger::log("[Voice] h264 alloc fail");
		return false;
	}
	std::memset(enc, 0, size_t(persist));
	std::memset(scratch, 0, size_t(scratchSz));
	std::memset(yuv, 0, size_t(kW * kH * 3 / 2));
	if (H264E_init(static_cast<H264E_persist_t *>(enc), &p) != H264E_STATUS_SUCCESS) {
		Logger::log("[Voice] h264 init fail");
		return false;
	}
	Logger::log("[Voice] h264 %dx%d persist=%d scratch=%d", kW, kH, persist, scratchSz);
	return true;
}

void VoiceCam::rgb565ToI420(const uint8_t *rgb) {
	uint8_t *y = yuv;
	uint8_t *u = yuv + kW * kH;
	uint8_t *v = u + (kW * kH) / 4;
	const uint16_t *p = reinterpret_cast<const uint16_t *>(rgb);
	for (int j = 0; j < kH; j++) {
		for (int i = 0; i < kW; i++) {
			const uint16_t pix = p[j * kW + i];
			const int b = int((pix >> 11) & 31) << 3;
			const int g = int((pix >> 5) & 63) << 2;
			const int r = int(pix & 31) << 3;
			y[j * kW + i] = uint8_t(((66 * r + 129 * g + 25 * b + 128) >> 8) + 16);
			if ((j & 1) == 0 && (i & 1) == 0) {
				const int ui = (j / 2) * (kW / 2) + (i / 2);
				u[ui] = uint8_t(((-38 * r - 74 * g + 112 * b + 128) >> 8) + 128);
				v[ui] = uint8_t(((112 * r - 94 * g - 18 * b + 128) >> 8) + 128);
			}
		}
	}
}

void VoiceCam::configure(uint32_t select) {
	CAMU_SetSize(select, SIZE_QCIF, CONTEXT_A);
	CAMU_SetOutputFormat(select, OUTPUT_RGB_565, CONTEXT_A);
	CAMU_SetFrameRate(select, FRAME_RATE_5);
	CAMU_SetNoiseFilter(select, true);
	CAMU_SetAutoExposure(select, true);
	CAMU_SetAutoWhiteBalance(select, true);
	CAMU_SetTrimming(PORT_CAM1, false);
	u32 xfer = 0;
	CAMU_GetMaxBytes(&xfer, kW, kH);
	CAMU_SetTransferBytes(PORT_CAM1, xfer, kW, kH);
	bufSize = xfer;
}

void VoiceCam::pauseCapture() {
	if (camOn) {
		CAMU_StopCapture(PORT_CAM1);
		CAMU_Activate(SELECT_NONE);
		svcSleepThread(10 * 1000 * 1000);
	}
	if (camEvent) {
		svcCloseHandle(camEvent);
		camEvent = 0;
	}
	if (camOn) {
		camExit();
		camOn = false;
	}
	{
		std::lock_guard<std::mutex> lock(previewLock);
		havePreview = false;
	}
}

bool VoiceCam::startCapture() {
	if (camOn) {
		return true;
	}
	if (!camBuf) {
		camBuf = static_cast<uint8_t *>(memalign(0x1000, kRgbBytes));
		if (!camBuf) {
			return false;
		}
		std::memset(camBuf, 0, kRgbBytes);
	}
	if (camInit() != 0) {
		Logger::log("[Voice] cam init failed");
		return false;
	}
	camOn = true;
	innerOn = useInner.load();
	uint32_t sel = innerOn ? SELECT_IN1 : SELECT_OUT1;
	configure(sel);
	if (CAMU_Activate(sel) != 0) {
		Logger::log("[Voice] cam %s activate failed, trying other", innerOn ? "inner" : "outer");
		innerOn = !innerOn;
		useInner.store(innerOn);
		sel = innerOn ? SELECT_IN1 : SELECT_OUT1;
		configure(sel);
		if (CAMU_Activate(sel) != 0) {
			Logger::log("[Voice] cam activate failed");
			pauseCapture();
			return false;
		}
	}
	CAMU_ClearBuffer(PORT_CAM1);
	CAMU_StartCapture(PORT_CAM1);
	Handle ev = 0;
	if (CAMU_SetReceiving(&ev, camBuf, PORT_CAM1, kRgbBytes, s16(bufSize)) != 0) {
		Logger::log("[Voice] cam receive failed");
		pauseCapture();
		return false;
	}
	camEvent = ev;
	Logger::log("[Voice] %s cam %dx%d", innerOn ? "inner" : "outer", kW, kH);
	return true;
}

bool VoiceCam::start() {
	if (started && camOn) {
		return true;
	}
	if (!initEncoder()) {
		stop();
		return false;
	}
	if (!startCapture()) {
		return false;
	}
	started = true;
	return true;
}

void VoiceCam::stop() {
	pauseCapture();
	started = false;
	if (camBuf) {
		free(camBuf);
		camBuf = nullptr;
	}
	if (yuv) {
		free(yuv);
		yuv = nullptr;
	}
	if (enc) {
		free(enc);
		enc = nullptr;
	}
	if (scratch) {
		free(scratch);
		scratch = nullptr;
	}
	Logger::vfpSanitize();
}

void VoiceCam::apply() {
	if (!want.load()) {
		pauseCapture();
		return;
	}
	if (!started) {
		start();
		return;
	}
	if (!camOn || innerOn != useInner.load()) {
		pauseCapture();
		startCapture();
		started = camOn;
	}
}

void VoiceCam::storePreview() {
	std::lock_guard<std::mutex> lock(previewLock);
	const uint16_t *src = reinterpret_cast<const uint16_t *>(camBuf);
	uint16_t *dst = reinterpret_cast<uint16_t *>(preview);
	if (innerOn) {
		for (int j = 0; j < kH; j++) {
			for (int i = 0; i < kW; i++) {
				dst[j * kW + (kW - 1 - i)] = src[j * kW + i];
			}
		}
	} else {
		std::memcpy(preview, camBuf, kRgbBytes);
	}
	havePreview = true;
}

bool VoiceCam::copyPreview(uint8_t *rgb565, int max, int &w, int &h) {
	if (!rgb565 || max < int(kRgbBytes)) {
		return false;
	}
	std::lock_guard<std::mutex> lock(previewLock);
	if (!havePreview) {
		return false;
	}
	std::memcpy(rgb565, preview, kRgbBytes);
	w = kW;
	h = kH;
	return true;
}

bool VoiceCam::grabFrame() {
	if (!camEvent) {
		return false;
	}
	const Result wait = svcWaitSynchronization(camEvent, 0);
	if (wait != 0) {
		return false;
	}
	svcCloseHandle(camEvent);
	camEvent = 0;
	storePreview();
	Handle ev = 0;
	CAMU_SetReceiving(&ev, camBuf, PORT_CAM1, kRgbBytes, s16(bufSize));
	camEvent = ev;
	return true;
}

int VoiceCam::pullAnnexB(uint8_t *out, int max) {
	if (!started || !camOn || !enc || !scratch || !yuv || !out || max < 32) {
		return 0;
	}
	if (!grabFrame()) {
		return 0;
	}
	rgb565ToI420(camBuf);
	H264E_io_yuv_t frame;
	frame.yuv[0] = yuv;
	frame.yuv[1] = yuv + kW * kH;
	frame.yuv[2] = yuv + kW * kH + (kW * kH) / 4;
	frame.stride[0] = kW;
	frame.stride[1] = kW / 2;
	frame.stride[2] = kW / 2;
	H264E_run_param_t run;
	std::memset(&run, 0, sizeof(run));
	run.encode_speed = H264E_SPEED_FASTEST;
	run.desired_frame_bytes = 2000;
	run.qp_min = 28;
	run.qp_max = 45;
	run.desired_nalu_bytes = 1000;
	unsigned char *coded = nullptr;
	int codedLen = 0;
	Logger::vfpSanitize();
	const int err =
	    H264E_encode(static_cast<H264E_persist_t *>(enc), static_cast<H264E_scratch_t *>(scratch), &run, &frame,
	                 &coded, &codedLen);
	Logger::vfpSanitize();
	if (err != H264E_STATUS_SUCCESS || !coded || codedLen <= 0 || codedLen > max) {
		static int fails = 0;
		if (fails < 3) {
			fails++;
			Logger::log("[Voice] h264 encode %d n=%d", err, codedLen);
		}
		return 0;
	}
	std::memcpy(out, coded, size_t(codedLen));
	if (txLog < 3) {
		txLog++;
		Logger::log("[Voice] cam h264 %d", codedLen);
	}
	return codedLen;
}

static const int kRxW = 320;
static const int kRxH = 240;
static const int kNalMax = 0x40000;

static int readBit(const uint8_t *p, int len, int &bit) {
	if (bit / 8 >= len) {
		return 0;
	}
	const int v = (p[bit / 8] >> (7 - (bit & 7))) & 1;
	bit++;
	return v;
}

static int readUe(const uint8_t *p, int len, int &bit) {
	int z = 0;
	while (readBit(p, len, bit) == 0) {
		z++;
		if (z > 31) {
			return 0;
		}
	}
	int v = 0;
	for (int i = 0; i < z; i++) {
		v = (v << 1) | readBit(p, len, bit);
	}
	return ((1 << z) - 1) + v;
}

VoiceVideoRx::~VoiceVideoRx() { stop(); }

bool VoiceVideoRx::parseSps(const uint8_t *nal, int len) {
	if (!nal || len < 4 || (nal[0] & 0x1f) != 7) {
		return false;
	}
	int bit = 8;
	const int profile = nal[1];
	bit = 24;
	readUe(nal, len, bit);
	if (profile == 100 || profile == 110 || profile == 122 || profile == 244 || profile == 44 || profile == 83 ||
	    profile == 86 || profile == 118 || profile == 128 || profile == 138) {
		const int chroma = readUe(nal, len, bit);
		if (chroma == 3) {
			readBit(nal, len, bit);
		}
		readUe(nal, len, bit);
		readUe(nal, len, bit);
		readBit(nal, len, bit);
		if (readBit(nal, len, bit)) {
			for (int i = 0; i < (chroma != 3 ? 8 : 12); i++) {
				if (readBit(nal, len, bit)) {
					return false;
				}
			}
		}
	}
	readUe(nal, len, bit);
	const int poc = readUe(nal, len, bit);
	if (poc == 0) {
		readUe(nal, len, bit);
	} else if (poc == 1) {
		readBit(nal, len, bit);
		readUe(nal, len, bit);
		readUe(nal, len, bit);
		const int n = readUe(nal, len, bit);
		for (int i = 0; i < n; i++) {
			readUe(nal, len, bit);
		}
	}
	readUe(nal, len, bit);
	readBit(nal, len, bit);
	const int w = (readUe(nal, len, bit) + 1) * 16;
	const int h = (readUe(nal, len, bit) + 1) * 16;
	if (w < 16 || h < 16 || w > 1920 || h > 1088) {
		return false;
	}
	inW = w;
	inH = h;
	Logger::log("[Voice] remote sps %dx%d", w, h);
	return true;
}

bool VoiceVideoRx::start() {
	if (started) {
		return true;
	}
	bool n3ds = false;
	APT_CheckNew3DS(&n3ds);
	new3ds = n3ds;
	if (!n3ds) {
		Logger::log("[Voice] video rx needs New 3DS MVD");
		return false;
	}
	inBuf = static_cast<uint8_t *>(linearMemAlign(kNalMax, 0x40));
	outBuf = static_cast<uint8_t *>(linearMemAlign(kRxW * kRxH * 2, 0x40));
	if (!inBuf || !outBuf) {
		Logger::log("[Voice] mvd alloc fail");
		stop();
		return false;
	}
	std::memset(inBuf, 0, kNalMax);
	std::memset(outBuf, 0, kRxW * kRxH * 2);
	const Result r = mvdstdInit(MVDMODE_VIDEOPROCESSING, MVD_INPUT_H264, MVD_OUTPUT_RGB565, 0x800000, nullptr);
	if (r != 0) {
		Logger::log("[Voice] mvd init %08lx", (unsigned long)r);
		stop();
		return false;
	}
	started = true;
	Logger::log("[Voice] mvd rx %dx%d", kRxW, kRxH);
	return true;
}

void VoiceVideoRx::stop() {
	if (started) {
		mvdstdExit();
		started = false;
	}
	if (inBuf) {
		linearFree(inBuf);
		inBuf = nullptr;
	}
	if (outBuf) {
		linearFree(outBuf);
		outBuf = nullptr;
	}
	fu.clear();
	track = {};
	{
		std::lock_guard<std::mutex> lock(frameLock);
		haveFrame.store(false);
	}
	Logger::vfpSanitize();
}

void VoiceVideoRx::feedNal(const uint8_t *nal, int len) {
	if (!started || !inBuf || !outBuf || !nal || len < 1 || len + 4 > kNalMax) {
		return;
	}
	const int t = nal[0] & 0x1f;
	if (t == 7) {
		parseSps(nal, len);
	}
	inBuf[0] = 0;
	inBuf[1] = 0;
	inBuf[2] = 1;
	std::memcpy(inBuf + 3, nal, size_t(len));
	const int n = len + 3;
	GSPGPU_FlushDataCache(inBuf, n);
	Logger::vfpSanitize();
	MVDSTD_ProcessNALUnitOut tmp;
	std::memset(&tmp, 0, sizeof(tmp));
	const Result pr = mvdstdProcessVideoFrame(inBuf, n, 0, &tmp);
	Logger::vfpSanitize();
	if (!MVD_CHECKNALUPROC_SUCCESS(pr)) {
		if (txLog < 4) {
			txLog++;
			Logger::log("[Voice] mvd nal %08lx t=%d n=%d", (unsigned long)pr, t, len);
		}
		return;
	}
	if (pr == MVD_STATUS_PARAMSET || pr == MVD_STATUS_INCOMPLETEPROCESSING) {
		return;
	}
	MVDSTD_Config cfg;
	mvdstdGenerateDefaultConfig(&cfg, inW, inH, kRxW, kRxH, nullptr, reinterpret_cast<u32 *>(outBuf),
	                            reinterpret_cast<u32 *>(outBuf));
	const Result rr = mvdstdRenderVideoFrame(&cfg, true);
	Logger::vfpSanitize();
	if (rr != MVD_STATUS_OK) {
		return;
	}
	GSPGPU_InvalidateDataCache(outBuf, kRxW * kRxH * 2);
	std::lock_guard<std::mutex> lock(frameLock);
	std::memcpy(frame, outBuf, kRxW * kRxH * 2);
	haveFrame.store(true);
	track.haveFrame = true;
	if (txLog < 3) {
		txLog++;
		Logger::log("[Voice] mvd frame %dx%d <- %dx%d", kRxW, kRxH, inW, inH);
	}
}

void VoiceVideoRx::pushRtp(uint32_t ssrc, const uint8_t *pay, int len, bool marker) {
	if (!pay || len < 1) {
		return;
	}
	if (!started && !start()) {
		return;
	}
	bool switched = false;
	const uint32_t prev = track.ssrc;
	if (!acceptRemoteVideoSsrc(track, ssrc, osGetTime(), switched)) {
		return;
	}
	if (prev == 0) {
		Logger::log("[Voice] remote video ssrc=%u", (unsigned)ssrc);
	}
	if (switched) {
		Logger::log("[Voice] remote video switch %u -> %u", (unsigned)prev, (unsigned)ssrc);
		fu.clear();
		if (started) {
			mvdstdExit();
			started = false;
		}
		if (inBuf) {
			linearFree(inBuf);
			inBuf = nullptr;
		}
		if (outBuf) {
			linearFree(outBuf);
			outBuf = nullptr;
		}
		haveFrame.store(false);
		if (!start()) {
			return;
		}
	}
	std::vector<std::vector<uint8_t>> nals;
	depacketizeH264(pay, len, marker, fu, nals);
	for (const auto &nal : nals) {
		feedNal(nal.data(), int(nal.size()));
	}
}

bool VoiceVideoRx::copyFrame(uint8_t *rgb565, int max, int &w, int &h) {
	if (!rgb565 || max < kRxW * kRxH * 2) {
		return false;
	}
	std::lock_guard<std::mutex> lock(frameLock);
	if (!haveFrame.load()) {
		return false;
	}
	std::memcpy(rgb565, frame, kRxW * kRxH * 2);
	w = kRxW;
	h = kRxH;
	return true;
}

} // namespace Fluxer
