#pragma once

#include <obs.hpp>

#include <QImage>
#include <QRect>

#include <atomic>
#include <cstdint>
#include <mutex>
#include <vector>

namespace pm {

// Live thumbnails for the mixer dock. One graphics-thread tick renders every
// requested source into its box in a single atlas texture, stages it, and
// maps it on the next tick (the non-stalling pattern of CanvasSnapshot), so
// any number of previews costs one readback. Qt slices the atlas into tiles.
//
// Rendering a source does not make it active: callers that need a capture
// to produce frames while off air hold obs_source_inc_showing on it.
class PreviewAtlas {
public:
	struct Request {
		OBSWeakSource source;
		QSize box; // pixels; the source is drawn aspect-correct inside
		bool live = true; // false: refreshed about once a second
	};

	PreviewAtlas();
	~PreviewAtlas();

	PreviewAtlas(const PreviewAtlas &) = delete;
	PreviewAtlas &operator=(const PreviewAtlas &) = delete;

	// UI thread. Replaces the request list; returns each request's rect in
	// the atlas, in order.
	std::vector<QRect> setRequests(std::vector<Request> requests);

	// Only renders while active (the dock is visible).
	void setActive(bool active) { active_ = active; }
	void setFps(int fps) { interval_ = 1.0f / (float)std::max(1, fps); }

	// Most recent completed atlas, and a counter that changes with it.
	QImage latest() const;
	uint64_t frame() const { return frame_; }

private:
	static void tick(void *param, float seconds);
	void renderAndStage();
	void download();

	std::atomic<bool> active_ = false;
	std::atomic<float> interval_ = 1.0f / 30.0f;
	float elapsed_ = 0.0f;
	float staticElapsed_ = 0.0f;
	std::atomic<bool> redrawAll_ = true; // layout changed: clear and draw every box
	bool pending_ = false;

	std::mutex requestMutex_;
	std::vector<Request> requests_;
	std::vector<QRect> rects_;
	QSize atlasSize_;

	gs_texrender_t *texrender_ = nullptr;
	gs_stagesurf_t *stagesurf_ = nullptr;
	uint32_t stageWidth_ = 0;
	uint32_t stageHeight_ = 0;

	mutable std::mutex imageMutex_;
	QImage image_;
	std::atomic<uint64_t> frame_ = 0;
};

} // namespace pm
