// Save/load and obs-midi-mg import tests for the MIDI store. Needs libobs
// (obs_data) but not a running OBS.

#include "plugin/midi/midi-store.hpp"

#include <cstdio>
#include <string>

using namespace pm::midi;

static int failures = 0;

static void check(bool ok, const char *expr, int line)
{
	if (!ok) {
		std::printf("midi-store-tests.cpp:%d: CHECK failed: %s\n", line, expr);
		++failures;
	}
}

#define CHECK(cond) check((cond), #cond, __LINE__)

static void testConfigRoundTrip()
{
	MidiConfig config;
	config.profile.name = "Test Pad";
	config.profile.portMatch = "TestPad";
	config.profile.bankSize = 4;
	config.profile.controls = {
		{"F1", "Fader 1", {AddressType::ControlChange, 1, 1}},
		{"E1", "Encoder 1", {AddressType::ControlChange, 2, 20}, ControlKind::Relative, RelativeMode::BinaryOffset},
		{"P1", "Pad 1", {AddressType::Note, 10, 36}, ControlKind::Button},
	};
	config.profile.strips = {{"Strip 1", {{"F1", Param::Opacity}, {"E1", Param::Hue}, {"P1", Param::Mute}}}};
	config.ports = {"MIDIIN2 (TestPad)"};
	config.stripLinks = {3, 0};
	config.bank = 2;

	Binding blackout;
	blackout.address = {AddressType::Note, 10, 40};
	blackout.kind = ControlKind::Button;
	blackout.target = {Param::Blackout};
	blackout.response.buttonMode = ButtonMode::Momentary;
	Binding scroll;
	scroll.address = {AddressType::ControlChange, 1, 10};
	scroll.target = {Param::MasterFilterValue, 0, "Scroll Vertical"};
	scroll.response.invert = true;
	scroll.response.minimum = 0.25;
	scroll.response.softTakeover = false;
	Binding snapshot;
	snapshot.address = {AddressType::ProgramChange, 1, 2};
	snapshot.kind = ControlKind::Button;
	snapshot.target = {Param::RecallSnapshot, 0, "", 3};
	Binding grid;
	grid.address = {AddressType::ControlChange, 1, 30};
	grid.kind = ControlKind::Relative;
	grid.relative = RelativeMode::SignMagnitude;
	grid.target = {Param::GridWidth, 5};
	grid.response.step = 0.05;
	config.bindings = {blackout, scroll, snapshot, grid};

	obs_data_t *data = configToData(config);
	MidiConfig loaded = configFromData(data);
	obs_data_release(data);

	const Profile &p = loaded.profile;
	CHECK(p.name == "Test Pad" && p.portMatch == "TestPad" && p.bankSize == 4);
	CHECK(p.controls.size() == 3);
	CHECK(p.controls[1].kind == ControlKind::Relative && p.controls[1].relative == RelativeMode::BinaryOffset);
	CHECK(p.controls[1].address == (Address{AddressType::ControlChange, 2, 20}));
	CHECK(p.controls[2].kind == ControlKind::Button && p.controls[2].address.channel == 10);
	CHECK(p.strips.size() == 1 && p.strips[0].controls.size() == 3);
	CHECK(p.strips[0].controls[1].control == "E1" && p.strips[0].controls[1].role == Param::Hue);
	CHECK((loaded.ports == std::vector<std::string>{"MIDIIN2 (TestPad)"}));
	CHECK((loaded.stripLinks == std::vector<int>{3, 0}));
	CHECK(loaded.bank == 2);

	CHECK(loaded.bindings.size() == 4);
	const Binding &b0 = loaded.bindings[0];
	CHECK(b0.address == blackout.address && b0.kind == ControlKind::Button);
	CHECK(b0.target == blackout.target && b0.response.buttonMode == ButtonMode::Momentary);
	const Binding &b1 = loaded.bindings[1];
	CHECK(b1.target == scroll.target && b1.response.invert && !b1.response.softTakeover);
	CHECK(b1.response.minimum == 0.25 && !b1.response.maximum);
	CHECK(loaded.bindings[2].target == snapshot.target);
	CHECK(loaded.bindings[2].address.type == AddressType::ProgramChange);
	const Binding &b3 = loaded.bindings[3];
	CHECK(b3.kind == ControlKind::Relative && b3.relative == RelativeMode::SignMagnitude);
	CHECK(b3.target == grid.target && b3.response.step == 0.05);
}

static void testDefaultsAndBadInput()
{
	// Unknown targets and roles are skipped, duplicate control ids dropped,
	// values clamped.
	obs_data_t *data = obs_data_create_from_json(R"({
		"profile": {"controls": [{"id": "F1", "number": 300, "channel": 0}, {"id": "F1"}, {"label": "no id"}],
		            "strips": [{"controls": [{"control": "F1", "role": "opacity"},
		                                     {"control": "F1", "role": "blackout"},
		                                     {"control": "X9", "role": "hue"}]}]},
		"bank": 99,
		"bindings": [{"target": {"param": "from_the_future"}}, {"number": 7, "target": {"param": "hue", "channel": 2}}]
	})");
	MidiConfig loaded = configFromData(data);
	obs_data_release(data);

	CHECK(loaded.profile.name == "Generic");
	CHECK(loaded.profile.controls.size() == 1);
	CHECK(loaded.profile.controls[0].address.number == 127 && loaded.profile.controls[0].address.channel == 1);
	CHECK(loaded.profile.controls[0].label == "F1");
	// Only the per-channel role on a known control survives; the strip is named.
	CHECK(loaded.profile.strips.size() == 1 && loaded.profile.strips[0].controls.size() == 1);
	CHECK(loaded.profile.strips[0].name == "Strip 1");
	CHECK(loaded.bank == 31);
	CHECK(loaded.bindings.size() == 1 && loaded.bindings[0].target == (Target{Param::Hue, 2}));
	CHECK(loaded.bindings[0].kind == ControlKind::Absolute && loaded.bindings[0].response.softTakeover);

	CHECK(configFromData(nullptr).bindings.empty());
	CHECK(profileFromData(nullptr).controls.empty());
}

// An obs-midi-mg v3 config in the shape it saves, with generic names:
// faders and knobs on channel scenes, a not-yet-migrated "N - " pair, a
// duplicate workaround binding, a master filter knob, a disabled binding
// and one on some other scene.
static const char *kMmgConfig = R"json({
 "collections": [{"name": "Pad", "bindings": [
  {"name": "F1", "enabled": true,
   "messages": [{"device": "Test Pad", "type": {"string": "Control Change"}, "channel": {"number": 1}, "note": {"number": 1}}],
   "actions": [{"category": 11, "sub": 4, "source": "CH 1", "filter": "Opacity",
                "json": {"opacity": {"state": 2, "lower": 0, "higher": 1}}}]},
  {"name": "K1", "enabled": true,
   "messages": [{"device": "Test Pad", "type": {"string": "Control Change"}, "channel": {"number": 1}, "note": {"number": 15}}],
   "actions": [{"category": 11, "sub": 4, "source": "CH 1 FX", "filter": "Color Correction",
                "json": {"hue_shift": {"state": 2}, "opacity": {"state": 3}}}]},
  {"name": "F2", "enabled": true,
   "messages": [{"device": "Test Pad", "type": {"string": "Control Change"}, "channel": {"number": 1}, "note": {"number": 2}}],
   "actions": [{"category": 11, "sub": 4, "source": "2 - Clip", "filter": "Color Correction",
                "json": {"hue_shift": {"state": 3}, "opacity": {"state": 2}}}]},
  {"name": "K2", "enabled": true,
   "messages": [{"device": "Test Pad", "type": {"string": "Control Change"}, "channel": {"number": 1}, "note": {"number": 16}}],
   "actions": [{"category": 11, "sub": 4, "source": "2 - Clip", "filter": "Color Correction",
                "json": {"hue_shift": {"state": 2}, "opacity": {"state": 2}}}]},
  {"name": "F2 (2)", "enabled": true,
   "messages": [{"device": "Test Pad", "type": {"string": "Control Change"}, "channel": {"number": 1}, "note": {"number": 2}}],
   "actions": [{"category": 11, "sub": 4, "source": "2 - Other Clip", "filter": "Opacity",
                "json": {"opacity": {"state": 2}}}]},
  {"name": "K7", "enabled": true,
   "messages": [{"device": "Test Pad", "type": {"string": "Control Change"}, "channel": {"number": 1}, "note": {"number": 10}}],
   "actions": [{"category": 11, "sub": 4, "source": "Program Mix", "filter": "Scroll Vertical",
                "json": {"speed_y": {"state": 2, "lower": -500, "higher": 500}}}]},
  {"name": "Pad 1", "enabled": false,
   "messages": [{"device": "Other", "type": {"string": "Note On"}, "channel": {"number": 1}, "note": {"number": 36}}],
   "actions": [{"category": 11, "sub": 2, "source": "Some Scene", "filter": "Shake"}]},
  {"name": "Pad 2", "enabled": true,
   "messages": [{"device": "Test Pad", "type": {"string": "Note On"}, "channel": {"number": 1}, "note": {"number": 37}}],
   "actions": [{"category": 11, "sub": 4, "source": "Some Scene", "filter": "Shake", "json": {}}]}
 ]}],
 "devices": [], "version": "v3.0.3"
})json";

static void testImportObsMidiMg()
{
	obs_data_t *data = obs_data_create_from_json(kMmgConfig);
	ImportResult result = importObsMidiMg(data, "Program Mix");
	obs_data_release(data);

	auto find = [&](int cc) -> const Binding * {
		for (const Binding &b : result.bindings) {
			if (b.address == Address{AddressType::ControlChange, 1, cc}) {
				return &b;
			}
		}
		return nullptr;
	};
	CHECK(result.bindings.size() == 5);
	CHECK(find(1) && find(1)->target == (Target{Param::Opacity, 1}));
	CHECK(find(15) && find(15)->target == (Target{Param::Hue, 1}));
	// Unmigrated "N - " bindings map to the channel number.
	CHECK(find(2) && find(2)->target == (Target{Param::Opacity, 2}));
	// A knob driving hue (and stray opacity) is a hue binding.
	CHECK(find(16) && find(16)->target == (Target{Param::Hue, 2}));
	// The mix scene's filters become master filter bindings.
	CHECK(find(10) && find(10)->target == (Target{Param::MasterFilterValue, 0, "Scroll Vertical"}));
	CHECK(find(10)->kind == ControlKind::Absolute);

	// The duplicate F2, the disabled pad and the other-scene pad are noted.
	auto noted = [&](const std::string &text) {
		for (const std::string &n : result.notes) {
			if (n.find(text) != std::string::npos) {
				return true;
			}
		}
		return false;
	};
	CHECK(noted("F2 (2)") && noted("already bound"));
	CHECK(noted("Pad 1") && noted("disabled"));
	CHECK(noted("Pad 2"));
	CHECK((result.devices == std::vector<std::string>{"Test Pad"}));

	ImportResult empty = importObsMidiMg(nullptr, "Program Mix");
	CHECK(empty.bindings.empty() && !empty.notes.empty());
}

int main()
{
	testConfigRoundTrip();
	testDefaultsAndBadInput();
	testImportObsMidiMg();

	if (failures) {
		std::printf("%d check(s) failed\n", failures);
		return 1;
	}
	std::printf("all midi store tests passed\n");
	return 0;
}
