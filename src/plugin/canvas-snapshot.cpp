#include "plugin/canvas-snapshot.hpp"

#include <algorithm>
#include <cstring>

namespace pm {

namespace {
constexpr float kInterval = 0.1f; // seconds between thumbnails
}

CanvasSnapshot::CanvasSnapshot(int maxWidth) : maxWidth_(maxWidth)
{
	obs_add_tick_callback(tick, this);
}

CanvasSnapshot::~CanvasSnapshot()
{
	obs_remove_tick_callback(tick, this);
	obs_enter_graphics();
	gs_stagesurface_destroy(stagesurf_);
	gs_texrender_destroy(texrender_);
	obs_leave_graphics();
}

QImage CanvasSnapshot::latest() const
{
	std::lock_guard lock(imageMutex_);
	return image_;
}

void CanvasSnapshot::tick(void *param, float seconds)
{
	auto *self = static_cast<CanvasSnapshot *>(param);
	if (!self->active_) {
		return;
	}

	obs_enter_graphics();
	if (self->pending_) {
		self->download();
		self->pending_ = false;
	}

	self->elapsed_ += seconds;
	struct obs_video_info ovi;
	if (self->elapsed_ >= kInterval && obs_get_video_info(&ovi) && ovi.base_width && ovi.base_height) {
		self->elapsed_ = 0.0f;
		self->renderAndStage(ovi.base_width, ovi.base_height);
	}
	obs_leave_graphics();
}

void CanvasSnapshot::renderAndStage(uint32_t baseWidth, uint32_t baseHeight)
{
	uint32_t width = std::min<uint32_t>(baseWidth, (uint32_t)maxWidth_);
	uint32_t height = std::max<uint32_t>(1, (uint32_t)((uint64_t)baseHeight * width / baseWidth));

	if (!texrender_) {
		texrender_ = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	}
	if (!stagesurf_ || width != width_ || height != height_) {
		gs_stagesurface_destroy(stagesurf_);
		stagesurf_ = gs_stagesurface_create(width, height, GS_RGBA);
		width_ = width;
		height_ = height;
	}

	gs_texrender_reset(texrender_);
	if (!gs_texrender_begin_with_color_space(texrender_, width, height, GS_CS_SRGB)) {
		return;
	}
	struct vec4 clear;
	vec4_zero(&clear);
	gs_clear(GS_CLEAR_COLOR, &clear, 0.0f, 0);

	gs_viewport_push();
	gs_projection_push();
	gs_ortho(0.0f, (float)baseWidth, 0.0f, (float)baseHeight, -100.0f, 100.0f);
	gs_set_viewport(0, 0, width, height);
	gs_blend_state_push();
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_ZERO);

	obs_render_main_texture();

	gs_blend_state_pop();
	gs_projection_pop();
	gs_viewport_pop();
	gs_texrender_end(texrender_);

	gs_stage_texture(stagesurf_, gs_texrender_get_texture(texrender_));
	pending_ = true;
}

void CanvasSnapshot::download()
{
	uint8_t *data = nullptr;
	uint32_t linesize = 0;
	if (!stagesurf_ || !gs_stagesurface_map(stagesurf_, &data, &linesize)) {
		return;
	}

	QImage image((int)width_, (int)height_, QImage::Format_RGBX8888);
	const size_t rowBytes = std::min<size_t>(image.bytesPerLine(), linesize);
	for (uint32_t y = 0; y < height_; ++y) {
		std::memcpy(image.scanLine((int)y), data + (size_t)y * linesize, rowBytes);
	}
	gs_stagesurface_unmap(stagesurf_);

	std::lock_guard lock(imageMutex_);
	image_ = std::move(image);
}

} // namespace pm
