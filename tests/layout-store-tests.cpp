// Save/load tests for the layout serializer. Needs libobs (obs_data) but
// not a running OBS.

#include "plugin/layout-store.hpp"

#include <cmath>
#include <cstdio>

using namespace pm;

static int failures = 0;

static void check(bool ok, const char *expr, int line)
{
	if (!ok) {
		std::printf("layout-store-tests.cpp:%d: CHECK failed: %s\n", line, expr);
		++failures;
	}
}

#define CHECK(cond) check((cond), #cond, __LINE__)

static bool sameQuad(const Quad &a, const Quad &b)
{
	for (int i = 0; i < 4; ++i) {
		if (std::abs(a[i].x - b[i].x) > 1e-12 || std::abs(a[i].y - b[i].y) > 1e-12) {
			return false;
		}
	}
	return true;
}

static void testRoundTrip()
{
	Layout layout;
	Output projection;
	projection.id = "output-1";
	projection.name = "Left CRT";
	projection.enabled = false;
	projection.monitor = {"DISPLAY#ABC#5&3ea7488&1&UID512", "DISPLAY3 - CRT (640x480)"};
	Slice warped;
	warped.name = "Keystone";
	warped.enabled = false;
	warped.input = {Vec2{0.1, 0.0}, Vec2{0.6, 0.05}, Vec2{0.55, 0.5}, Vec2{0.12, 0.45}};
	warped.output = rectQuad(0, 0, 0.5, 1);
	projection.slices = {warped, Slice{}};
	Output preview;
	preview.id = "preview-1";
	preview.kind = OutputKind::Preview;
	layout.outputs = {projection, preview};

	obs_data_t *data = layoutToData(layout);
	Layout loaded = layoutFromData(data);
	obs_data_release(data);

	CHECK(loaded.outputs.size() == 2);
	const Output &p = loaded.outputs[0];
	CHECK(p.id == "output-1" && p.name == "Left CRT" && !p.enabled);
	CHECK(p.kind == OutputKind::Projection);
	CHECK(p.monitor.devicePath == projection.monitor.devicePath);
	CHECK(p.monitor.label == projection.monitor.label);
	CHECK(p.slices.size() == 2);
	CHECK(p.slices[0].name == "Keystone" && !p.slices[0].enabled);
	CHECK(sameQuad(p.slices[0].input, warped.input));
	CHECK(sameQuad(p.slices[0].output, warped.output));
	CHECK(p.slices[1].enabled);
	CHECK(loaded.outputs[1].kind == OutputKind::Preview);
}

static void testMissingKeysUseDefaults()
{
	// A hand-written file with only ids: outputs and slices default to
	// enabled and slices to the full canvas / full window.
	obs_data_t *data = obs_data_create_from_json(
		R"({"version": 1, "outputs": [{"id": "output-1", "slices": [{}]}]})");
	Layout loaded = layoutFromData(data);
	obs_data_release(data);

	CHECK(loaded.outputs.size() == 1);
	CHECK(loaded.outputs[0].enabled);
	CHECK(loaded.outputs[0].kind == OutputKind::Projection);
	CHECK(loaded.outputs[0].slices.size() == 1);
	CHECK(loaded.outputs[0].slices[0].enabled);
	CHECK(sameQuad(loaded.outputs[0].slices[0].input, rectQuad(0, 0, 1, 1)));
}

static void testDuplicateIdsMadeUnique()
{
	obs_data_t *data = obs_data_create_from_json(
		R"({"outputs": [{"id": "output-1"}, {"id": "output-1"}, {"id": ""}]})");
	Layout loaded = layoutFromData(data);
	obs_data_release(data);

	CHECK(loaded.outputs.size() == 3);
	CHECK(loaded.outputs[0].id == "output-1");
	CHECK(loaded.outputs[1].id != "output-1" && !loaded.outputs[1].id.empty());
	CHECK(loaded.outputs[2].id != loaded.outputs[1].id && !loaded.outputs[2].id.empty());
}

static void testNullAndEmpty()
{
	CHECK(layoutFromData(nullptr).outputs.empty());
	obs_data_t *data = obs_data_create();
	CHECK(layoutFromData(data).outputs.empty());
	obs_data_release(data);
}

int main()
{
	testRoundTrip();
	testMissingKeysUseDefaults();
	testDuplicateIdsMadeUnique();
	testNullAndEmpty();

	if (failures) {
		std::printf("%d check(s) failed\n", failures);
		return 1;
	}
	std::printf("all layout store tests passed\n");
	return 0;
}
