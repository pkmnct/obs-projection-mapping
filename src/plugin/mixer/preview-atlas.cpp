#include "plugin/mixer/preview-atlas.hpp"

#include <algorithm>
#include <cstring>

namespace pm {

namespace {

constexpr int kMaxAtlasWidth = 2048;
constexpr int kGap = 2;
constexpr float kStaticInterval = 1.0f; // seconds between static refreshes

} // namespace

PreviewAtlas::PreviewAtlas()
{
	obs_add_tick_callback(tick, this);
}

PreviewAtlas::~PreviewAtlas()
{
	obs_remove_tick_callback(tick, this);
	obs_enter_graphics();
	gs_stagesurface_destroy(stagesurf_);
	gs_texrender_destroy(texrender_);
	obs_leave_graphics();
}

std::vector<QRect> PreviewAtlas::setRequests(std::vector<Request> requests)
{
	// Shelf packing, left to right in rows no wider than the maximum.
	std::vector<QRect> rects;
	int x = 0, y = 0, rowHeight = 0, width = 0;
	for (const Request &r : requests) {
		const QSize box(std::min(r.box.width(), kMaxAtlasWidth), r.box.height());
		if (x > 0 && x + box.width() > kMaxAtlasWidth) {
			x = 0;
			y += rowHeight + kGap;
			rowHeight = 0;
		}
		rects.emplace_back(QPoint(x, y), box);
		x += box.width() + kGap;
		width = std::max(width, x);
		rowHeight = std::max(rowHeight, box.height());
	}

	std::lock_guard lock(requestMutex_);
	requests_ = std::move(requests);
	rects_ = rects;
	atlasSize_ = rects.empty() ? QSize() : QSize(std::max(1, width), std::max(1, y + rowHeight));
	redrawAll_ = true;
	return rects;
}

QImage PreviewAtlas::latest() const
{
	std::lock_guard lock(imageMutex_);
	return image_;
}

void PreviewAtlas::tick(void *param, float seconds)
{
	auto *self = static_cast<PreviewAtlas *>(param);
	if (!self->active_) {
		return;
	}

	obs_enter_graphics();
	if (self->pending_) {
		self->download();
		self->pending_ = false;
	}
	self->elapsed_ += seconds;
	self->staticElapsed_ += seconds;
	if (self->elapsed_ >= self->interval_) {
		self->elapsed_ = 0.0f;
		self->renderAndStage();
	}
	obs_leave_graphics();
}

void PreviewAtlas::renderAndStage()
{
	std::vector<Request> requests;
	std::vector<QRect> rects;
	QSize size;
	{
		std::lock_guard lock(requestMutex_);
		requests = requests_;
		rects = rects_;
		size = atlasSize_;
	}
	if (size.isEmpty()) {
		return;
	}

	const auto width = (uint32_t)size.width(), height = (uint32_t)size.height();
	bool resized = false;
	if (!texrender_) {
		texrender_ = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	}
	if (!stagesurf_ || width != stageWidth_ || height != stageHeight_) {
		gs_stagesurface_destroy(stagesurf_);
		stagesurf_ = gs_stagesurface_create(width, height, GS_RGBA);
		stageWidth_ = width;
		stageHeight_ = height;
		resized = true;
	}

	const bool redrawAll = redrawAll_.exchange(false) || resized;
	const bool drawStatic = redrawAll || staticElapsed_ >= kStaticInterval;
	if (drawStatic) {
		staticElapsed_ = 0.0f;
	}

	// The texture keeps its contents between frames, so boxes that are not
	// redrawn this frame (static tiles) keep their last picture.
	gs_texrender_reset(texrender_);
	if (!gs_texrender_begin_with_color_space(texrender_, width, height, GS_CS_SRGB)) {
		return;
	}
	if (redrawAll) {
		vec4 clear;
		vec4_zero(&clear);
		gs_clear(GS_CLEAR_COLOR, &clear, 0.0f, 0);
	}

	gs_viewport_push();
	gs_projection_push();
	gs_blend_state_push();

	gs_effect_t *solid = obs_get_base_effect(OBS_EFFECT_SOLID);
	gs_eparam_t *color = gs_effect_get_param_by_name(solid, "color");

	for (size_t i = 0; i < requests.size() && i < rects.size(); ++i) {
		if (!requests[i].live && !drawStatic) {
			continue;
		}
		const QRect &box = rects[i];

		// Black background for the box (gs_clear ignores the viewport).
		gs_set_viewport(box.x(), box.y(), box.width(), box.height());
		gs_ortho(0.0f, (float)box.width(), 0.0f, (float)box.height(), -100.0f, 100.0f);
		gs_blend_function(GS_BLEND_ONE, GS_BLEND_ZERO);
		vec4 black;
		vec4_set(&black, 0.0f, 0.0f, 0.0f, 1.0f);
		gs_effect_set_vec4(color, &black);
		while (gs_effect_loop(solid, "Solid")) {
			gs_draw_sprite(nullptr, 0, (uint32_t)box.width(), (uint32_t)box.height());
		}

		OBSSourceAutoRelease source = obs_weak_source_get_source(requests[i].source);
		if (!source) {
			continue;
		}
		const uint32_t cx = obs_source_get_width(source), cy = obs_source_get_height(source);
		if (!cx || !cy) {
			continue;
		}
		// Aspect-correct inside the box.
		const double scale = std::min((double)box.width() / cx, (double)box.height() / cy);
		const int w = std::max(1, (int)(cx * scale)), h = std::max(1, (int)(cy * scale));
		gs_set_viewport(box.x() + (box.width() - w) / 2, box.y() + (box.height() - h) / 2, w, h);
		gs_ortho(0.0f, (float)cx, 0.0f, (float)cy, -100.0f, 100.0f);
		gs_blend_function(GS_BLEND_SRCALPHA, GS_BLEND_INVSRCALPHA);
		obs_source_video_render(source);
	}

	gs_blend_state_pop();
	gs_projection_pop();
	gs_viewport_pop();
	gs_texrender_end(texrender_);

	gs_stage_texture(stagesurf_, gs_texrender_get_texture(texrender_));
	pending_ = true;
}

void PreviewAtlas::download()
{
	uint8_t *data = nullptr;
	uint32_t linesize = 0;
	if (!stagesurf_ || !gs_stagesurface_map(stagesurf_, &data, &linesize)) {
		return;
	}

	QImage image((int)stageWidth_, (int)stageHeight_, QImage::Format_RGBX8888);
	const size_t rowBytes = std::min<size_t>(image.bytesPerLine(), linesize);
	for (uint32_t y = 0; y < stageHeight_; ++y) {
		std::memcpy(image.scanLine((int)y), data + (size_t)y * linesize, rowBytes);
	}
	gs_stagesurface_unmap(stagesurf_);

	std::lock_guard lock(imageMutex_);
	image_ = std::move(image);
	++frame_;
}

} // namespace pm
