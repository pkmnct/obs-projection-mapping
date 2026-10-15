#pragma once

#include <obs.h>

#include <QImage>

#include <atomic>
#include <mutex>

namespace pm {

// Low-rate, low-resolution copy of the program canvas for editor
// thumbnails. Follows OBS's ScreenshotObj: render the main texture into a
// texrender, stage it, and map it on a later tick so the GPU never stalls.
class CanvasSnapshot {
public:
	explicit CanvasSnapshot(int maxWidth = 640);
	~CanvasSnapshot();

	CanvasSnapshot(const CanvasSnapshot &) = delete;
	CanvasSnapshot &operator=(const CanvasSnapshot &) = delete;

	// Only does work while active (e.g. while the editor is visible).
	void setActive(bool active) { active_ = active; }

	// Most recent completed frame; null until the first one arrives.
	QImage latest() const;

private:
	static void tick(void *param, float seconds);
	void renderAndStage(uint32_t baseWidth, uint32_t baseHeight);
	void download();

	const int maxWidth_;
	std::atomic<bool> active_ = false;
	float elapsed_ = 0.0f;
	bool pending_ = false;

	gs_texrender_t *texrender_ = nullptr;
	gs_stagesurf_t *stagesurf_ = nullptr;
	uint32_t width_ = 0;
	uint32_t height_ = 0;

	mutable std::mutex imageMutex_;
	QImage image_;
};

} // namespace pm
