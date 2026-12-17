// Save/load tests for the mixer serializer. Needs libobs (obs_data) but
// not a running OBS.

#include "plugin/mixer/mixer-store.hpp"

#include <cstdio>

using namespace pm;

static int failures = 0;

static void check(bool ok, const char *expr, int line)
{
	if (!ok) {
		std::printf("mixer-store-tests.cpp:%d: CHECK failed: %s\n", line, expr);
		++failures;
	}
}

#define CHECK(cond) check((cond), #cond, __LINE__)

static MixerState roundTrip(const MixerState &state)
{
	obs_data_t *data = mixerToData(state);
	MixerState loaded = mixerFromData(data);
	obs_data_release(data);
	return loaded;
}

static void testRoundTrip()
{
	MixerState state;
	state.configured = true;
	state.masterLevel = 0.75;
	state.settings.mixScene = "Program Mix";
	state.settings.gridShader = "C:/Shaders/Grid.shader";
	state.settings.transitionMs = 400;
	state.settings.blackoutMs = 0;
	state.settings.previewFps = 15;
	state.settings.livePreviews = false;
	state.settings.snapshotsIncludeLevels = true;
	state.settings.defaultFit = FitMode::Fill;
	setChannelCount(state, 8);
	setChannelCount(state, 6); // CH 7 and 8 kept but hidden
	assign(state, 1, "uuid-a");
	assign(state, 7, "uuid-b");
	state.channels[0].transitionMs = 1000;
	addToLibrary(state, "uuid-c");

	SourcePlacement p;
	p.fit = FitMode::Free;
	p.posX = -1.25;
	p.posY = 0.5;
	p.rot = 180;
	p.scaleX = 1.42;
	p.scaleRefHeight = 768;
	p.boundsType = BoundsType::ScaleOuter;
	p.cropToBounds = true;
	p.cropLeft = 16;
	rememberPlacement(state, "uuid-a", p);
	SourcePlacement fill;
	fill.fit = FitMode::Fill;
	rememberPlacement(state, "uuid-b", fill);

	Snapshot snap;
	snap.name = "Verse";
	ChannelSnapshot c;
	c.sourceUuid = "uuid-a";
	c.blendMode = "additive";
	c.colorJson = R"({"hue_shift":90.0})";
	c.gridJson = R"({"enabled":true,"settings":{"gridWidth":2}})";
	c.keyJson = R"({"enabled":true,"settings":{"similarity":300}})";
	c.hasLevels = true;
	c.opacity = 0.5;
	c.visible = false;
	snap.channels = {c, ChannelSnapshot{}};
	saveSnapshot(state, snap);

	MixerState loaded = roundTrip(state);
	CHECK(loaded.configured);
	CHECK(loaded.masterLevel == 0.75);
	CHECK(loaded.settings.mixScene == "Program Mix");
	CHECK(loaded.settings.gridShader == "C:/Shaders/Grid.shader");
	CHECK(loaded.settings.distortShader == state.settings.distortShader);

	// The old one-machine default paths load as the built-ins.
	MixerState legacy;
	legacy.settings.gridShader = MixerSettings::kLegacyGridShader;
	legacy.settings.distortShader = MixerSettings::kLegacyDistortShader;
	MixerState migrated = roundTrip(legacy);
	CHECK(migrated.settings.gridShader.empty() && migrated.settings.distortShader.empty());
	CHECK(loaded.settings.channelCount == 6);
	CHECK(loaded.settings.transitionMs == 400 && loaded.settings.blackoutMs == 0);
	CHECK(loaded.settings.previewFps == 15 && !loaded.settings.livePreviews);
	CHECK(loaded.settings.snapshotsIncludeLevels);
	CHECK(loaded.settings.defaultFit == FitMode::Fill);
	CHECK(loaded.channels.size() == 8);
	CHECK(loaded.channels[0].sourceUuid == "uuid-a" && loaded.channels[0].transitionMs == 1000);
	CHECK(loaded.channels[1].sourceUuid.empty() && loaded.channels[1].transitionMs == -1);
	CHECK(loaded.channels[6].sourceUuid == "uuid-b");
	CHECK((loaded.library == std::vector<std::string>{"uuid-a", "uuid-b", "uuid-c"}));

	auto a = recallPlacement(loaded, "uuid-a");
	CHECK(a.has_value());
	CHECK(a->fit == FitMode::Free && a->posX == -1.25 && a->posY == 0.5 && a->rot == 180);
	CHECK(a->scaleX == 1.42 && a->scaleY == 1.0 && a->scaleRefHeight == 768);
	CHECK(a->boundsType == BoundsType::ScaleOuter && a->cropToBounds && a->cropLeft == 16);
	CHECK(recallPlacement(loaded, "uuid-b")->fit == FitMode::Fill);

	CHECK(loaded.snapshots.size() == 1);
	const Snapshot &s = loaded.snapshots[0];
	CHECK(s.name == "Verse" && s.channels.size() == 2);
	CHECK(s.channels[0] == c);
	CHECK(s.channels[1] == ChannelSnapshot{});
}

static void testDefaultsAndClamping()
{
	// A hand-written file: missing keys default, bad values clamp, and a
	// loaded source missing from the library list is added back.
	obs_data_t *data = obs_data_create_from_json(
		R"({"configured": true, "master_level": 3.0,
		    "settings": {"channel_count": 99, "preview_fps": 0},
		    "channels": [{"source": "x"}, {}],
		    "placements": [{"source": "x"}, {"fit": "stretch"}]})");
	MixerState loaded = mixerFromData(data);
	obs_data_release(data);

	CHECK(loaded.configured);
	CHECK(loaded.masterLevel == 1.0);
	CHECK(loaded.settings.mixScene == "VJ Mix");
	CHECK(loaded.settings.channelCount == kMaxChannels);
	CHECK(loaded.channels.size() == (size_t)kMaxChannels);
	CHECK(loaded.settings.previewFps == 1);
	CHECK(loaded.settings.defaultFit == FitMode::Stretch);
	CHECK(loaded.channels[0].sourceUuid == "x" && loaded.channels[0].transitionMs == -1);
	CHECK((loaded.library == std::vector<std::string>{"x"}));
	// Placements without a source are dropped; missing fields default.
	CHECK(loaded.placements.size() == 1);
	CHECK(loaded.placements["x"].fit == FitMode::Fit && loaded.placements["x"].scaleX == 1.0);
}

static void testNullAndEmpty()
{
	MixerState fromNull = mixerFromData(nullptr);
	CHECK(!fromNull.configured && fromNull.channels.empty());
	obs_data_t *data = obs_data_create();
	MixerState fromEmpty = mixerFromData(data);
	obs_data_release(data);
	CHECK(!fromEmpty.configured);
	CHECK(fromEmpty.channels.size() == (size_t)kHardwareStrips);
	CHECK(fromEmpty.settings.channelCount == kHardwareStrips);
}

static void testOldDefaultMixScene()
{
	// The old default is kept as saved; the mixer replaces it only when the
	// scene could not be the mix scene (it needs the collection's scenes).
	MixerState state;
	state.settings.mixScene = "Main Scene";
	CHECK(roundTrip(state).settings.mixScene == "Main Scene");
}

int main()
{
	testRoundTrip();
	testDefaultsAndClamping();
	testNullAndEmpty();
	testOldDefaultMixScene();

	if (failures) {
		std::printf("%d check(s) failed\n", failures);
		return 1;
	}
	std::printf("all mixer store tests passed\n");
	return 0;
}
