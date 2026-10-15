#include "plugin/renderer.hpp"

#include <obs-module.h>
#include <graphics/vec3.h>


namespace pm::render {

namespace {

gs_effect_t *mappingEffect = nullptr;
gs_eparam_t *imageParam = nullptr;
gs_eparam_t *homographyRows[3] = {};

// 0xRRGGBB -> the 0xAABBGGRR packing vec4_from_rgba expects.
uint32_t opaqueRgba(uint32_t rgb)
{
	return 0xFF000000u | ((rgb & 0xFF) << 16) | (rgb & 0xFF00) | ((rgb >> 16) & 0xFF);
}

void setHomography(const Mat3 &h)
{
	for (int row = 0; row < 3; ++row) {
		struct vec3 v;
		vec3_set(&v, (float)h(row, 0), (float)h(row, 1), (float)h(row, 2));
		gs_effect_set_vec3(homographyRows[row], &v);
	}
}

// gs_render_stop() on a b_new batch binds a temporary vertex buffer, draws,
// and destroys it, but the D3D11 backend keeps it as the current buffer.
// Any later vertexless draw (e.g. async video conversion) then reads freed
// memory, so always unbind after drawing.
void endBatch(enum gs_draw_mode mode)
{
	gs_render_stop(mode);
	gs_load_vertexbuffer(nullptr);
}

// Draws a quad given in normalized window coordinates, sampling the surface
// through outputToInput.
void drawMapped(gs_texture_t *surface, const Quad &output, const Mat3 &outputToInput, uint32_t cx, uint32_t cy)
{
	gs_effect_set_texture_srgb(imageParam, surface);
	setHomography(outputToInput);

	while (gs_effect_loop(mappingEffect, "Draw")) {
		gs_render_start(true);
		for (int i : {0, 1, 3, 2}) { // TL, TR, BL, BR as a triangle strip
			gs_texcoord((float)output[i].x, (float)output[i].y, 0);
			gs_vertex2f((float)(output[i].x * cx), (float)(output[i].y * cy));
		}
		endBatch(GS_TRISTRIP);
	}
}

// Line segments in window pixels, drawn with the solid effect.
void drawLines(const std::vector<Vec2> &segments, uint32_t color)
{
	if (segments.empty()) {
		return;
	}
	gs_effect_t *solid = obs_get_base_effect(OBS_EFFECT_SOLID);
	struct vec4 c;
	vec4_from_rgba(&c, color);
	gs_effect_set_vec4(gs_effect_get_param_by_name(solid, "color"), &c);

	while (gs_effect_loop(solid, "Solid")) {
		gs_render_start(true);
		for (const Vec2 &p : segments) {
			gs_vertex2f((float)p.x, (float)p.y);
		}
		endBatch(GS_LINES);
	}
}

void appendOutline(std::vector<Vec2> &segments, const Quad &q)
{
	for (size_t i = 0; i < 4; ++i) {
		segments.push_back(q[i]);
		segments.push_back(q[(i + 1) % 4]);
	}
}

Quad toPixels(const Quad &q, double cx, double cy)
{
	Quad r;
	for (size_t i = 0; i < 4; ++i) {
		r[i] = {q[i].x * cx, q[i].y * cy};
	}
	return r;
}

// Outline, diagonals and a 4x4 grid following the slice output quad
// projectively, for aligning physical displays.
void drawTestPattern(const SliceRender &slice, uint32_t cx, uint32_t cy)
{
	Quad px = toPixels(slice.output, cx, cy);
	auto squareToQuad = unitSquareToQuad(px);
	if (!squareToQuad) {
		return;
	}

	std::vector<Vec2> grid;
	for (int i = 1; i < 4; ++i) {
		double t = i / 4.0;
		grid.push_back(squareToQuad->apply({t, 0}));
		grid.push_back(squareToQuad->apply({t, 1}));
		grid.push_back(squareToQuad->apply({0, t}));
		grid.push_back(squareToQuad->apply({1, t}));
	}
	drawLines(grid, 0xFF808080);

	std::vector<Vec2> frame;
	appendOutline(frame, px);
	frame.insert(frame.end(), {px[0], px[2], px[1], px[3]});
	drawLines(frame, 0xFFFFFFFF);
}

void drawPreview(gs_texture_t *surface, const OutputRender &output, uint32_t cx, uint32_t cy)
{
	struct obs_video_info ovi;
	if (!obs_get_video_info(&ovi)) {
		return;
	}

	// Letterbox the surface into the window, in normalized window units.
	Quad fit = fitQuad(ovi.base_width, ovi.base_height, cx, cy);
	Quad fitNorm;
	for (size_t i = 0; i < 4; ++i) {
		fitNorm[i] = {fit[i].x / cx, fit[i].y / cy};
	}
	auto windowToSurface = quadToQuad(fitNorm, rectQuad(0, 0, 1, 1));
	if (surface && windowToSurface) {
		drawMapped(surface, fitNorm, *windowToSurface, cx, cy);
	}

	auto surfaceToWindow = unitSquareToQuad(fit);
	if (!surfaceToWindow) {
		return;
	}
	for (const OverlayQuad &o : output.overlay) {
		Quad q;
		for (size_t i = 0; i < 4; ++i) {
			q[i] = surfaceToWindow->apply(o.input[i]);
		}
		std::vector<Vec2> segments;
		appendOutline(segments, q);
		drawLines(segments, opaqueRgba(outputColor(o.colorIndex)));
	}
}

} // namespace

bool init()
{
	char *path = obs_module_file("effects/projection.effect");
	if (!path) {
		blog(LOG_ERROR, "[projection-mapping] effects/projection.effect not found");
		return false;
	}

	obs_enter_graphics();
	char *errors = nullptr;
	mappingEffect = gs_effect_create_from_file(path, &errors);
	obs_leave_graphics();
	bfree(path);

	if (!mappingEffect) {
		blog(LOG_ERROR, "[projection-mapping] failed to compile projection.effect: %s", errors ? errors : "");
		bfree(errors);
		return false;
	}
	bfree(errors);

	imageParam = gs_effect_get_param_by_name(mappingEffect, "image");
	homographyRows[0] = gs_effect_get_param_by_name(mappingEffect, "h_row0");
	homographyRows[1] = gs_effect_get_param_by_name(mappingEffect, "h_row1");
	homographyRows[2] = gs_effect_get_param_by_name(mappingEffect, "h_row2");
	return true;
}

void shutdown()
{
	if (!mappingEffect) {
		return;
	}
	obs_enter_graphics();
	gs_effect_destroy(mappingEffect);
	obs_leave_graphics();
	mappingEffect = nullptr;
	imageParam = nullptr;
	homographyRows[0] = homographyRows[1] = homographyRows[2] = nullptr;
}

void drawOutput(const OutputRender &output, uint32_t cx, uint32_t cy)
{
	if (!mappingEffect || cx == 0 || cy == 0) {
		return;
	}

	gs_viewport_push();
	gs_projection_push();
	gs_ortho(0.0f, (float)cx, 0.0f, (float)cy, -100.0f, 100.0f);
	gs_set_viewport(0, 0, cx, cy);

	gs_blend_state_push();
	gs_enable_blending(false);
	const bool previousSrgb = gs_framebuffer_srgb_enabled();
	gs_enable_framebuffer_srgb(true);

	gs_texture_t *surface = obs_get_main_texture();

	if (output.kind == OutputKind::Preview) {
		drawPreview(surface, output, cx, cy);
	} else {
		for (const SliceRender &slice : output.slices) {
			if (output.testPattern) {
				drawTestPattern(slice, cx, cy);
			} else if (surface) {
				drawMapped(surface, slice.output, slice.outputToInput, cx, cy);
			}
		}
	}

	gs_enable_framebuffer_srgb(previousSrgb);
	gs_blend_state_pop();
	gs_projection_pop();
	gs_viewport_pop();
}

} // namespace pm::render
