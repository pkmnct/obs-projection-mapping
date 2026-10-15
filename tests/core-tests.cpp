// Minimal standalone tests for the mapping core (no OBS, no framework).

#include "core/geometry.hpp"
#include "core/layout.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace pm;

static int failures = 0;

static void check(bool ok, const char *expr, int line)
{
	if (!ok) {
		std::printf("core-tests.cpp:%d: CHECK failed: %s\n", line, expr);
		++failures;
	}
}

#define CHECK(cond) check((cond), #cond, __LINE__)

static bool approx(Vec2 a, Vec2 b, double eps = 1e-9)
{
	return std::abs(a.x - b.x) < eps && std::abs(a.y - b.y) < eps;
}

static void testCornersMapExactly()
{
	Quad from = rectQuad(0, 0, 1, 1);
	Quad to = {Vec2{0.1, 0.2}, Vec2{0.9, 0.05}, Vec2{0.8, 0.95}, Vec2{0.2, 0.7}};
	auto h = quadToQuad(from, to);
	CHECK(h.has_value());
	for (int i = 0; i < 4; ++i) {
		CHECK(approx(h->apply(from[i]), to[i]));
	}
}

static void testRectToRectIsAffineScale()
{
	auto h = quadToQuad(rectQuad(0, 0, 1, 1), rectQuad(0.25, 0.5, 0.5, 0.25));
	CHECK(h.has_value());
	CHECK(approx(h->apply({0.5, 0.5}), {0.5, 0.625}));
	CHECK(std::abs((*h)(2, 0)) < 1e-12);
	CHECK(std::abs((*h)(2, 1)) < 1e-12);
}

static void testInverseRoundTrip()
{
	Quad a = {Vec2{0, 0}, Vec2{2, 0.3}, Vec2{1.7, 1.9}, Vec2{-0.2, 1}};
	Quad b = {Vec2{5, 5}, Vec2{9, 4}, Vec2{10, 10}, Vec2{4, 9}};
	auto h = quadToQuad(a, b);
	auto hi = quadToQuad(b, a);
	CHECK(h && hi);
	Vec2 p{0.7, 0.4};
	CHECK(approx(hi->apply(h->apply(p)), p, 1e-7));
}

static void testDegenerateQuadFails()
{
	Quad collinear = {Vec2{0, 0}, Vec2{1, 0}, Vec2{2, 0}, Vec2{0, 1}};
	CHECK(!quadToQuad(rectQuad(0, 0, 1, 1), collinear).has_value());
	CHECK(!isConvex(collinear));
}

static void testConvexity()
{
	CHECK(isConvex(rectQuad(0, 0, 1, 1)));
	Quad bowtie = {Vec2{0, 0}, Vec2{1, 1}, Vec2{1, 0}, Vec2{0, 1}};
	CHECK(!isConvex(bowtie));
}

static void testFitQuadLetterbox()
{
	// 4:3 surface in a 16:9 window -> pillarbox.
	Quad q = fitQuad(640, 480, 1920, 1080);
	CHECK(approx(q[0], {240, 0}));
	CHECK(approx(q[2], {1680, 1080}));
}

static void testBuildRenderSkipsDisabledSlices()
{
	Layout layout;
	Output out;
	out.id = "output-1";
	Slice on;
	on.input = rectQuad(0, 0, 0.5, 0.5);
	Slice off;
	off.enabled = false;
	out.slices = {on, off};
	layout.outputs.push_back(out);

	OutputRender r = buildRender(layout, layout.outputs[0], false);
	CHECK(r.slices.size() == 1);
	// Window centre samples the centre of the input quad.
	CHECK(approx(r.slices[0].outputToInput.apply({0.5, 0.5}), {0.25, 0.25}));

	Output preview;
	preview.kind = OutputKind::Preview;
	OutputRender pr = buildRender(layout, preview, false);
	CHECK(pr.overlay.size() == 1);
}

static void testUniqueId()
{
	Layout layout;
	Output a;
	a.id = "output-1";
	layout.outputs.push_back(a);
	CHECK(layout.uniqueId("output") == "output-2");
}

static void testArrangeNativeSizeWhenItFits()
{
	// Three 640x480 CRTs on a 1920x1080 canvas sit side by side at 1:1.
	auto rects = arrangeOnCanvas({{640, 480}, {640, 480}, {640, 480}}, {1920, 1080});
	CHECK(rects.size() == 3);
	CHECK(approx(rects[1][0], {640.0 / 1920, 0}));
	CHECK(approx(rects[2][2], {1.0, 480.0 / 1080}));
}

static void testArrangeWrapsAndScales()
{
	// Six 1920x1080 displays cannot fit at 1:1; result must stay on canvas.
	std::vector<Size> sizes(6, Size{1920, 1080});
	auto rects = arrangeOnCanvas(sizes, {1920, 1080});
	CHECK(rects.size() == 6);
	for (const Quad &q : rects) {
		auto b = quadBounds(q);
		CHECK(b[0] >= -1e-9 && b[1] >= -1e-9);
		CHECK(b[0] + b[2] <= 1 + 1e-9 && b[1] + b[3] <= 1 + 1e-9);
	}
}

static void testProjectionIndexSkipsPreviews()
{
	Layout layout;
	Output preview;
	preview.id = "preview-1";
	preview.kind = OutputKind::Preview;
	Output a;
	a.id = "output-1";
	layout.outputs = {preview, a};
	CHECK(projectionIndex(layout, "output-1") == 0);
	CHECK(projectionIndex(layout, "preview-1") == -1);
}

static void testArrangeLikeDesktop()
{
	// The rig from the field: two CRTs side by side with one above-left,
	// positions slightly off as hand-dragged in Windows display settings.
	std::vector<Rect> desktop = {
		{-2048, 273, 1024, 768},  // bottom-left
		{-1024, 275, 1024, 768},  // bottom-right
		{-2052, -495, 1024, 768}, // top-left
	};
	auto rects = arrangeLikeDesktop(desktop, {1920, 1080});
	CHECK(rects.size() == 3);
	// After alignment the span is 2048 x 1536 (top row snapped to the left
	// edge and bottom row top), scaled by 1080 / 1536.
	const double s = 1080.0 / 1536.0;
	CHECK(approx(rects[2][0], {0, 0}));
	CHECK(approx(rects[0][0], {0, 768 * s / 1080}));
	CHECK(approx(rects[1][0], {1024 * s / 1920, 768 * s / 1080}));
	CHECK(std::abs(rects[0][0].y - rects[1][0].y) < 1e-12);
}

static void testFitCanvasToSlices()
{
	// Three 4:3 boxes arranged 2x2-minus-one on a 1920x1080 canvas, each
	// 720x540 canvas px, feeding 1024x768 CRTs.
	std::vector<Quad> inputs = {
		rectQuad(0, 0, 0.375, 0.5),
		rectQuad(0, 0.5, 0.375, 0.5),
		rectQuad(0.375, 0.5, 0.375, 0.5),
	};
	std::vector<Size> native(3, Size{1024, 768});
	CanvasFit fit = fitCanvasToSlices(inputs, native, {1920, 1080});
	CHECK(std::abs(fit.canvas.width - 2048) < 1e-9);
	CHECK(std::abs(fit.canvas.height - 1536) < 1e-9);
	// Arrangement kept, margin trimmed: the bottom-right box fills the
	// bottom-right quadrant.
	CHECK(approx(fit.inputs[2][0], {0.5, 0.5}));
	CHECK(approx(fit.inputs[2][2], {1.0, 1.0}));
}

static void testFitCanvasRespectsMaxSide()
{
	std::vector<Quad> inputs = {rectQuad(0, 0, 0.01, 0.01)};
	CanvasFit fit = fitCanvasToSlices(inputs, {{3840, 2160}}, {1920, 1080}, 4096);
	CHECK(fit.canvas.width <= 4096 && fit.canvas.height <= 4096);
	CHECK(std::fmod(fit.canvas.width, 2.0) == 0 && std::fmod(fit.canvas.height, 2.0) == 0);
}

static void testConcaveQuadIsNotConvex()
{
	// Arrow head: one corner pushed inside.
	Quad concave = {Vec2{0, 0}, Vec2{1, 0}, Vec2{0.3, 0.3}, Vec2{0, 1}};
	CHECK(!isConvex(concave));
	// Same shape at a tiny scale is judged the same way.
	Quad tiny = concave;
	for (Vec2 &p : tiny) {
		p = {p.x * 1e-4, p.y * 1e-4};
	}
	CHECK(!isConvex(tiny));
	CHECK(isConvex(rectQuad(0, 0, 1e-4, 1e-4)));
}

static void testBuildRenderRejectsBadQuads()
{
	Layout layout;
	Output out;
	out.id = "output-1";
	Slice bowtie;
	bowtie.output = {Vec2{0, 0}, Vec2{1, 1}, Vec2{1, 0}, Vec2{0, 1}};
	Slice degenerate;
	degenerate.input = {Vec2{0, 0}, Vec2{1, 0}, Vec2{2, 0}, Vec2{0, 1}};
	Slice concave;
	concave.output = {Vec2{0, 0}, Vec2{1, 0}, Vec2{0.3, 0.3}, Vec2{0, 1}};
	Slice good;
	out.slices = {bowtie, degenerate, concave, good};
	layout.outputs.push_back(out);
	CHECK(buildRender(layout, layout.outputs[0], false).slices.size() == 1);
}

static void testApplyOnHorizonIsFinite()
{
	Mat3 h;
	h.m = {1, 0, 0, 0, 1, 0, 1, 0, 0}; // w = x, zero at x = 0
	Vec2 p = h.apply({0, 1});
	CHECK(std::isfinite(p.x) && std::isfinite(p.y));
}

static void testRemapToBoundsKeepsShape()
{
	Quad warp = {Vec2{0.1, 0}, Vec2{1, 0.2}, Vec2{0.9, 1}, Vec2{0, 0.8}};
	Quad r = remapToBounds(warp, 2, 3, 4, 5);
	CHECK(approx(r[0], {2 + 0.4, 3}));
	CHECK(approx(r[1], {6, 3 + 1}));
	auto b = quadBounds(r);
	CHECK(std::abs(b[0] - 2) < 1e-12 && std::abs(b[1] - 3) < 1e-12);
	CHECK(std::abs(b[2] - 4) < 1e-12 && std::abs(b[3] - 5) < 1e-12);
}

static void testAlignToleranceBoundary()
{
	// Tops 32 px apart align (tolerance is inclusive); 33 px apart do not.
	auto aligned = arrangeLikeDesktop({{0, 0, 100, 100}, {100, 32, 100, 100}}, {1000, 1000}, 32.0);
	CHECK(std::abs(aligned[0][0].y - aligned[1][0].y) < 1e-12);
	auto apart = arrangeLikeDesktop({{0, 0, 100, 100}, {100, 33, 100, 100}}, {1000, 1000}, 32.0);
	CHECK(std::abs(apart[0][0].y - apart[1][0].y) > 1e-6);
}

static void testAlignIsOrderIndependent()
{
	// 0, 30, 60 with tolerance 32: 0 and 30 group, 60 stays separate,
	// whatever order the displays are listed in.
	std::vector<Rect> forward = {{0, 0, 10, 10}, {0, 30, 10, 10}, {0, 60, 10, 10}};
	std::vector<Rect> reverse = {forward[2], forward[1], forward[0]};
	auto a = arrangeLikeDesktop(forward, {1000, 1000}, 32.0);
	auto b = arrangeLikeDesktop(reverse, {1000, 1000}, 32.0);
	for (int i = 0; i < 3; ++i) {
		CHECK(approx(a[i][0], b[2 - i][0]));
	}
	CHECK(std::abs(a[0][0].y - a[1][0].y) < 1e-12);
	CHECK(std::abs(a[1][0].y - a[2][0].y) > 1e-6);
}

static void testFitCanvasWithWarpedInput()
{
	// A keystoned input still fits by its bounding box and keeps its shape.
	Quad warp = {Vec2{0.1, 0.1}, Vec2{0.5, 0.15}, Vec2{0.45, 0.6}, Vec2{0.15, 0.55}};
	CanvasFit fit = fitCanvasToSlices({warp}, {{800, 600}}, {1920, 1080});
	auto b = quadBounds(fit.inputs[0]);
	CHECK(approx({b[0], b[1]}, {0, 0}) && approx({b[2], b[3]}, {1, 1}));
	CHECK(isConvex(fit.inputs[0]));
	// Bounding box was 0.4 x 0.5 of 1920x1080 = 768 x 540; needs 800x600.
	const double scale = std::max(800.0 / 768.0, 600.0 / 540.0);
	CHECK(std::abs(fit.canvas.width - 2.0 * std::round(768 * scale / 2.0)) < 1e-9);
}

int main()
{
	testConcaveQuadIsNotConvex();
	testBuildRenderRejectsBadQuads();
	testApplyOnHorizonIsFinite();
	testRemapToBoundsKeepsShape();
	testAlignToleranceBoundary();
	testAlignIsOrderIndependent();
	testFitCanvasWithWarpedInput();
	testFitCanvasToSlices();
	testFitCanvasRespectsMaxSide();
	testArrangeLikeDesktop();
	testArrangeNativeSizeWhenItFits();
	testArrangeWrapsAndScales();
	testProjectionIndexSkipsPreviews();
	testCornersMapExactly();
	testRectToRectIsAffineScale();
	testInverseRoundTrip();
	testDegenerateQuadFails();
	testConvexity();
	testFitQuadLetterbox();
	testBuildRenderSkipsDisabledSlices();
	testUniqueId();

	if (failures) {
		std::printf("%d check(s) failed\n", failures);
		return 1;
	}
	std::printf("all core tests passed\n");
	return 0;
}
