// Standalone tests for the VJ mixer core (no OBS, no framework).

#include "core/mixer.hpp"

#include <cmath>
#include <cstdio>

using namespace pm;

static int failures = 0;

static void check(bool ok, const char *expr, int line)
{
	if (!ok) {
		std::printf("mixer-tests.cpp:%d: CHECK failed: %s\n", line, expr);
		++failures;
	}
}

#define CHECK(cond) check((cond), #cond, __LINE__)

static bool near(double a, double b, double eps = 1e-9)
{
	return std::abs(a - b) < eps;
}

static MixerState sixChannels()
{
	MixerState state;
	setChannelCount(state, 6);
	return state;
}

static void testAssignAndClear()
{
	MixerState state = sixChannels();
	CHECK(state.channels.size() == 6);
	CHECK(assign(state, 6, "clip-a").empty());
	CHECK(assign(state, 6, "logo") == "clip-a");
	CHECK(state.channels[5].sourceUuid == "logo");
	// Assigned sources join the library once.
	CHECK(state.library.size() == 2);
	assign(state, 2, "logo");
	CHECK(state.library.size() == 2);
	CHECK((channelsWithSource(state, "logo") == std::vector<int>{2, 6}));
	CHECK(clear(state, 6) == "logo");
	CHECK(state.channels[5].sourceUuid.empty());
	// Out-of-range channels are ignored.
	CHECK(assign(state, 0, "x").empty());
	CHECK(assign(state, 7, "x").empty());
	CHECK(state.library.size() == 2);
}

static void testChannelCountKeepsExtraChannels()
{
	MixerState state = sixChannels();
	CHECK(setChannelCount(state, 8) == 8);
	assign(state, 8, "camera");
	CHECK(setChannelCount(state, 6) == 6);
	// Hidden, not deleted: the assignment survives going back up.
	CHECK(state.channels.size() == 8);
	CHECK(channelsWithSource(state, "camera").empty());
	setChannelCount(state, 8);
	CHECK(state.channels[7].sourceUuid == "camera");
	CHECK(setChannelCount(state, 0) == 1);
	CHECK(setChannelCount(state, 1000) == kMaxChannels);
}

static void testPlacementRoundTrip()
{
	PixelTransform t;
	t.posX = 300;
	t.posY = -40;
	t.rot = 180;
	t.scaleX = 1.42;
	t.scaleY = 1.5;
	t.cropLeft = 8;
	t.cropBottom = 12;
	SourcePlacement p = placementFromPixels(t, {1024, 768});
	PixelTransform back = placementToPixels(p, {1024, 768});
	CHECK(near(back.posX, 300) && near(back.posY, -40));
	CHECK(near(back.scaleX, 1.42) && near(back.scaleY, 1.5));
	CHECK(back.rot == 180 && back.cropLeft == 8 && back.cropBottom == 12);

	// Doubling the canvas doubles positions and scale, as OBS does for its
	// own items.
	PixelTransform big = placementToPixels(p, {2048, 1536});
	CHECK(near(big.posX, 600) && near(big.posY, -80));
	CHECK(near(big.scaleX, 2.84));
	// A wider canvas keeps the height scale and keeps the item centred
	// where it was relative to the canvas centre (libobs semantics).
	PixelTransform wide = placementToPixels(p, {2048, 768});
	CHECK(near(wide.scaleX, 1.42));
	CHECK(near(wide.posX - 1024, 300 - 512));
}

static void testRememberAndRecall()
{
	MixerState state = sixChannels();
	CHECK(!recallPlacement(state, "cam").has_value());
	SourcePlacement p;
	p.fit = FitMode::Free;
	p.posX = 0.25;
	rememberPlacement(state, "cam", p);
	auto recalled = recallPlacement(state, "cam");
	CHECK(recalled && recalled->posX == 0.25 && recalled->fit == FitMode::Free);
	rememberPlacement(state, "", p);
	CHECK(state.placements.size() == 1);
}

static void testFitModes()
{
	PixelTransform base;
	base.cropTop = 10;
	PixelTransform fit = fitTransform(FitMode::Fit, {1024, 768}, base);
	CHECK(fit.boundsType == BoundsType::ScaleInner && fit.boundsX == 1024 && fit.boundsY == 768);
	CHECK(fit.posX == 0 && fit.posY == 0 && fit.alignment == kAlignTopLeft);
	CHECK(fit.cropTop == 10 && !fit.cropToBounds);
	PixelTransform fill = fitTransform(FitMode::Fill, {1024, 768}, base);
	CHECK(fill.boundsType == BoundsType::ScaleOuter && fill.cropToBounds);
	CHECK(fitTransform(FitMode::Stretch, {1024, 768}).boundsType == BoundsType::Stretch);

	// Fit placements refit to the new canvas, whatever their stored bounds.
	SourcePlacement p = placementFromPixels(fill, {1024, 768}, FitMode::Fill);
	PixelTransform refit = placementToPixels(p, {2048, 768});
	CHECK(refit.boundsX == 2048 && refit.boundsY == 768 && refit.boundsType == BoundsType::ScaleOuter);
}

static void testChannelPrefix()
{
	CHECK(channelPrefix("6 - Clip") == 6);
	CHECK(channelPrefix("3 - Capture - Name With - Dashes") == 3);
	CHECK(channelPrefix("12 - Twelve") == 12);
	CHECK(channelPrefix("Main Scene") == 0);
	CHECK(channelPrefix("6- Clip") == 0);
	CHECK(channelPrefix("6 -Clip") == 0);
	CHECK(channelPrefix("123 - Too long") == 0);
	CHECK(channelPrefix("") == 0);
}

static void testSeedPrefersVisibleInMix()
{
	// Three "6 - " sources, only one of them visible in the mix.
	std::vector<SeedCandidate> candidates = {
		{"vis", "1 - Visualizer", true, true, 0},
		{"five", "5 - Visualizer B", true, false, 1},
		{"scope", "6 - Scope", true, false, 4},
		{"clip", "6 - Clip", true, true, 5},
		{"scope2", "6 - Scope 2", false, false, -1},
		{"vis2", "1 - Visualizer 2", false, false, -1},
		{"logo", "6 - Logo", true, false, 11},
		{"other", "Overlay", true, false, 14},
	};
	auto seeds = seedFromPrefixes(candidates, 6);
	CHECK(seeds.size() == 6);
	CHECK(seeds[0] == "vis");
	CHECK(seeds[1].empty());
	CHECK(seeds[4] == "five"); // hidden but in the mix beats not in the mix
	CHECK(seeds[5] == "clip");

	// Among visible ones the topmost wins; with none in the mix, the first.
	auto top = seedFromPrefixes({{"a", "2 - A", true, true, 1}, {"b", "2 - B", true, true, 3}}, 6);
	CHECK(top[1] == "b");
	auto first = seedFromPrefixes({{"a", "2 - A"}, {"b", "2 - B"}}, 6);
	CHECK(first[1] == "a");
	// Prefixes beyond the channel count are ignored.
	CHECK(seedFromPrefixes({{"x", "7 - X"}}, 6) == std::vector<std::string>(6));
}

static void testSaveSnapshotOverwritesByName()
{
	MixerState state = sixChannels();
	CHECK(saveSnapshot(state, {"A", {}}) == 0);
	CHECK(saveSnapshot(state, {"B", {}}) == 1);
	Snapshot again{"A", {ChannelSnapshot{}}};
	CHECK(saveSnapshot(state, again) == 0);
	CHECK(state.snapshots.size() == 2 && state.snapshots[0].channels.size() == 1);
}

static void testRecallPlanSkipsUnchangedAndMissing()
{
	auto channel = [](const char *uuid, const char *hue) {
		ChannelSnapshot c;
		c.sourceUuid = uuid;
		c.colorJson = hue;
		return c;
	};
	Snapshot current{"live", {channel("a", "{}"), channel("b", "{}"), channel("c", "{}"), channel("d", "{}")}};
	Snapshot target{"A", {channel("a", "{}"), channel("x", "{}"), channel("c", "{\"hue_shift\":90}"),
			      channel("gone", "{}")}};
	target.channels[0].blendMode = "additive";

	auto plan = snapshotRecallPlan(current, target, [](const std::string &uuid) { return uuid != "gone"; });
	CHECK(plan.size() == 3);
	CHECK(plan[0].channel == 1 && plan[0].changeBlend && !plan[0].changeSource && !plan[0].changeFx);
	CHECK(plan[1].channel == 2 && plan[1].changeSource && !plan[1].changeFx);
	CHECK(plan[2].channel == 3 && plan[2].changeFx && !plan[2].changeSource);
	// Channel 4's source was deleted: skipped, no crash.

	// Levels only count when the snapshot has them.
	Snapshot quiet = current;
	quiet.channels[0].opacity = 0.0;
	CHECK(snapshotRecallPlan(current, quiet, [](const std::string &) { return true; }).empty());
	quiet.channels[0].hasLevels = true;
	auto levels = snapshotRecallPlan(current, quiet, [](const std::string &) { return true; });
	CHECK(levels.size() == 1 && levels[0].changeLevels);

	// Clearing a channel needs no source to exist.
	Snapshot cleared = current;
	cleared.channels[1].sourceUuid.clear();
	auto clearPlan = snapshotRecallPlan(current, cleared, [](const std::string &) { return false; });
	CHECK(clearPlan.size() == 1 && clearPlan[0].channel == 2 && clearPlan[0].changeSource);

	// A key differing from the live one is an FX change; a snapshot saved
	// before channels had a key leaves the live key alone.
	Snapshot keyed = current;
	keyed.channels[0].keyJson = R"({"enabled":true})";
	CHECK(snapshotRecallPlan(keyed, current, [](const std::string &) { return true; }).empty());
	// Nor does a live channel without a key filter count as changed.
	CHECK(snapshotRecallPlan(current, keyed, [](const std::string &) { return true; }).empty());
	Snapshot otherKey = keyed;
	otherKey.channels[0].keyJson = R"({"enabled":false})";
	auto keyPlan = snapshotRecallPlan(otherKey, keyed, [](const std::string &) { return true; });
	CHECK(keyPlan.size() == 1 && keyPlan[0].channel == 1 && keyPlan[0].changeFx);
}

static void testNamesAndHints()
{
	CHECK(channelSceneName(3) == "CH 3");
	CHECK(channelFxSceneName(3) == "CH 3 FX");
	CHECK(hardwareHint(1) == "F1 / K1");
	CHECK(hardwareHint(6) == "F6 / K6");
	CHECK(hardwareHint(7) == "mouse only");
}

int main()
{
	testAssignAndClear();
	testChannelCountKeepsExtraChannels();
	testPlacementRoundTrip();
	testRememberAndRecall();
	testFitModes();
	testChannelPrefix();
	testSeedPrefersVisibleInMix();
	testSaveSnapshotOverwritesByName();
	testRecallPlanSkipsUnchangedAndMissing();
	testNamesAndHints();

	if (failures) {
		std::printf("%d check(s) failed\n", failures);
		return 1;
	}
	std::printf("all mixer tests passed\n");
	return 0;
}
