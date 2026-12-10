#ifndef WEBRTC_VIDEO_H
#define WEBRTC_VIDEO_H

#include "fluxer/webrtc_h264.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

namespace Fluxer {

class VoiceCam {
  public:
	~VoiceCam();
	bool start();
	void stop();
	void apply();
	void setWanted(bool on) { want.store(on); }
	void setInner(bool inner) { useInner.store(inner); }
	bool wanted() const { return want.load(); }
	bool inner() const { return useInner.load(); }
	bool sending() const { return started && camOn; }
	int pullAnnexB(uint8_t *out, int max);
	bool copyPreview(uint8_t *rgb565, int max, int &w, int &h);

  private:
	bool initEncoder();
	bool grabFrame();
	void rgb565ToI420(const uint8_t *rgb);
	void pauseCapture();
	bool startCapture();
	void configure(uint32_t select);
	void storePreview();

	std::atomic<bool> want{false};
	std::atomic<bool> useInner{true};
	bool started = false;
	bool camOn = false;
	bool innerOn = true;
	void *enc = nullptr;
	void *scratch = nullptr;
	uint8_t *camBuf = nullptr;
	uint8_t *yuv = nullptr;
	uint32_t camEvent = 0;
	uint32_t bufSize = 0;
	int txLog = 0;
	std::mutex previewLock;
	uint8_t preview[176 * 144 * 2]{};
	bool havePreview = false;
};

class VoiceVideoRx {
  public:
	~VoiceVideoRx();
	bool start();
	void stop();
	void pushRtp(uint32_t ssrc, const uint8_t *pay, int len, bool marker);
	bool copyFrame(uint8_t *rgb565, int max, int &w, int &h);
	bool hasFrame() const { return haveFrame.load(); }

  private:
	void feedNal(const uint8_t *nal, int len);
	bool parseSps(const uint8_t *nal, int len);

	bool started = false;
	std::atomic<bool> haveFrame{false};
	bool new3ds = false;
	RemoteVideoTrack track;
	int inW = 320;
	int inH = 240;
	uint8_t *inBuf = nullptr;
	uint8_t *outBuf = nullptr;
	std::vector<uint8_t> fu;
	std::mutex frameLock;
	uint8_t frame[320 * 240 * 2]{};
	int txLog = 0;
};

} // namespace Fluxer

#endif
