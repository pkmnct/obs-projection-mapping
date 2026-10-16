// Standalone tests for the MIDI core (no OBS, no MIDI library).

#include "core/midi.hpp"

#include <cmath>
#include <cstdio>

using namespace pm::midi;

static int failures = 0;

static void check(bool ok, const char *expr, int line)
{
	if (!ok) {
		std::printf("midi-tests.cpp:%d: CHECK failed: %s\n", line, expr);
		++failures;
	}
}

#define CHECK(cond) check((cond), #cond, __LINE__)

static bool near(double a, double b, double eps = 1e-9)
{
	return std::abs(a - b) < eps;
}

static Message cc(int number, int value, int channel = 1)
{
	return {MessageType::ControlChange, channel, number, value};
}

static Message noteOn(int number, int velocity = 100, int channel = 1)
{
	return {MessageType::NoteOn, channel, number, velocity};
}

static Message noteOff(int number, int channel = 1)
{
	return {MessageType::NoteOff, channel, number, 0};
}

// A small two-strip controller: faders CC 1-2, knobs CC 11-12, pads 36-37.
static MidiConfig twoStrips()
{
	MidiConfig config;
	Profile &p = config.profile;
	p.name = "Test";
	p.portMatch = "test ctl";
	p.controls = {
		{"F1", "Fader 1", {AddressType::ControlChange, 1, 1}},
		{"F2", "Fader 2", {AddressType::ControlChange, 1, 2}},
		{"K1", "Knob 1", {AddressType::ControlChange, 1, 11}},
		{"K2", "Knob 2", {AddressType::ControlChange, 1, 12}},
		{"P1", "Pad 1", {AddressType::Note, 1, 36}, ControlKind::Button},
		{"P2", "Pad 2", {AddressType::Note, 1, 37}, ControlKind::Button},
	};
	p.strips = {
		{"Strip 1", {{"F1", Param::Opacity}, {"K1", Param::Hue}, {"P1", Param::Mute}}},
		{"Strip 2", {{"F2", Param::Opacity}, {"K2", Param::Hue}, {"P2", Param::Mute}}},
	};
	return config;
}

static void testParse()
{
	const uint8_t on[] = {0x92, 36, 100};
	auto m = parse(on);
	CHECK(m && m->type == MessageType::NoteOn && m->channel == 3 && m->number == 36 && m->value == 100);
	// Note on with velocity 0 is a note off.
	const uint8_t zero[] = {0x90, 36, 0};
	CHECK(parse(zero)->type == MessageType::NoteOff);
	const uint8_t control[] = {0xB0, 7, 127};
	CHECK(parse(control)->type == MessageType::ControlChange && parse(control)->value == 127);
	const uint8_t bend[] = {0xE0, 0x7F, 0x7F};
	CHECK(parse(bend)->type == MessageType::PitchBend && parse(bend)->value == 16383);
	const uint8_t program[] = {0xC5, 4};
	CHECK(parse(program)->type == MessageType::ProgramChange && parse(program)->channel == 6);
	// Truncated, system and data bytes are ignored.
	const uint8_t shortCc[] = {0xB0, 7};
	const uint8_t clock[] = {0xF8};
	const uint8_t data[] = {0x40, 0x40};
	CHECK(!parse(shortCc) && !parse(clock) && !parse(data));
	CHECK(!parse({}));
}

static void testAddresses()
{
	CHECK(addressOf(noteOn(36)) == addressOf(noteOff(36)));
	CHECK(!(addressOf(cc(36, 1)) == addressOf(noteOn(36))));
	CHECK(describe(addressOf(cc(3, 0))) == "CC 3 ch1");
	CHECK(describe(addressOf(noteOn(36, 1, 10))) == "Note 36 ch10");
}

static void testStripsFollowLinksAndBanks()
{
	MidiConfig config = twoStrips();
	auto r = resolve(config, cc(1, 127));
	CHECK(r.size() == 1 && r[0].fromStrip && r[0].target.param == Param::Opacity && r[0].target.channel == 1);
	CHECK(r[0].controlId == "F1");
	CHECK(resolve(config, cc(12, 0))[0].target.channel == 2);

	// Relink strip 1 to CH 4.
	config.stripLinks = {4};
	CHECK(resolve(config, cc(1, 0))[0].target.channel == 4);
	CHECK(resolve(config, cc(2, 0))[0].target.channel == 2); // unlinked entries keep their default

	// Bank 1 of 2-strip banks: strips drive CH 6 and CH 4.
	config.bank = 1;
	CHECK(bankSize(config) == 2);
	CHECK(resolve(config, cc(1, 0))[0].target.channel == 6);
	CHECK(resolve(config, cc(2, 0))[0].target.channel == 4);
	config.profile.bankSize = 6;
	CHECK(resolve(config, cc(2, 0))[0].target.channel == 8);

	// Link 0 = unlinked: the strip drives nothing.
	config.stripLinks = {0};
	CHECK(resolve(config, cc(1, 0)).empty());

	// Unknown controls resolve to nothing.
	CHECK(resolve(twoStrips(), cc(99, 0)).empty());
}

static void testDirectBindingsWin()
{
	MidiConfig config = twoStrips();
	Binding b;
	b.address = {AddressType::ControlChange, 1, 1};
	b.target = {Param::GridWidth, 3};
	bind(config, b);
	auto r = resolve(config, cc(1, 64));
	CHECK(r.size() == 1 && !r[0].fromStrip && r[0].target.param == Param::GridWidth);
	CHECK(r[0].target.channel == 3 && r[0].controlId == "F1");

	// One target per control: binding again replaces.
	b.target = {Param::MasterLevel};
	bind(config, b);
	CHECK(config.bindings.size() == 1 && resolve(config, cc(1, 64))[0].target.param == Param::MasterLevel);

	// The strip role on F1 is overridden, so CH 1 opacity has no address.
	CHECK(addressesFor(config, {Param::Opacity, 1}).empty());
	CHECK(addressesFor(config, {Param::Opacity, 2}).size() == 1);
	CHECK(addressesFor(config, {Param::MasterLevel}).size() == 1);

	CHECK(unbind(config, {Param::MasterLevel}) == 1);
	CHECK(resolve(config, cc(1, 64))[0].fromStrip);
	CHECK(addressesFor(config, {Param::Opacity, 1}).size() == 1);
}

static void testAbsoluteScaling()
{
	Resolved r;
	r.target = {Param::Hue, 1};
	Action a = actionFor(r, cc(1, 0));
	CHECK(a.type == ActionType::Set && near(a.value, -180));
	CHECK(near(actionFor(r, cc(1, 127)).value, 180));
	r.response.invert = true;
	CHECK(near(actionFor(r, cc(1, 127)).value, -180));

	// Trimmed range, and integer params round.
	r = {};
	r.target = {Param::Opacity, 1};
	r.response.minimum = 0.2;
	r.response.maximum = 0.8;
	CHECK(near(actionFor(r, cc(1, 127)).value, 0.8));
	r = {};
	r.target = {Param::GridWidth, 1};
	CHECK(actionFor(r, cc(1, 64)).value == std::round(1 + 64 / 127.0 * 31));

	// A fader on a switch thresholds at the middle.
	r = {};
	r.target = {Param::Mute, 1};
	CHECK(actionFor(r, cc(1, 70)).type == ActionType::SetOn && actionFor(r, cc(1, 70)).value == 1.0);
	CHECK(actionFor(r, cc(1, 10)).value == 0.0);

	// A fader on a trigger fires only at the top.
	r.target = {Param::NextSource, 1};
	CHECK(actionFor(r, cc(1, 126)).type == ActionType::None);
	CHECK(actionFor(r, cc(1, 127)).type == ActionType::Trigger);
}

static void testButtons()
{
	Resolved r;
	r.kind = ControlKind::Button;
	r.target = {Param::Blackout};

	// Toggle: press flips, release does nothing.
	CHECK(actionFor(r, noteOn(36)).type == ActionType::Toggle);
	CHECK(actionFor(r, noteOff(36)).type == ActionType::None);

	// Momentary: on while held.
	r.response.buttonMode = ButtonMode::Momentary;
	Action press = actionFor(r, noteOn(36));
	Action release = actionFor(r, noteOff(36));
	CHECK(press.type == ActionType::SetOn && press.value == 1.0);
	CHECK(release.type == ActionType::SetOn && release.value == 0.0);

	// CC buttons: 127 presses, 0 releases.
	CHECK(actionFor(r, cc(20, 127)).value == 1.0 && actionFor(r, cc(20, 0)).value == 0.0);

	// Triggers fire on press only.
	r.target = {Param::RecallSnapshot, 0, "", 2};
	CHECK(actionFor(r, noteOn(36)).type == ActionType::Trigger);
	CHECK(actionFor(r, noteOff(36)).type == ActionType::None);

	// Continuous targets: momentary jumps between the range ends.
	r.target = {Param::Opacity, 1};
	r.response.buttonMode = ButtonMode::Momentary;
	CHECK(near(actionFor(r, noteOn(36)).value, 1.0) && near(actionFor(r, noteOff(36)).value, 0.0));
	r.response.buttonMode = ButtonMode::Toggle;
	CHECK(actionFor(r, noteOn(36)).type == ActionType::Toggle);
}

static void testRelativeEncoders()
{
	CHECK(relativeTicks(1, RelativeMode::TwosComplement) == 1);
	CHECK(relativeTicks(127, RelativeMode::TwosComplement) == -1);
	CHECK(relativeTicks(65, RelativeMode::BinaryOffset) == 1);
	CHECK(relativeTicks(63, RelativeMode::BinaryOffset) == -1);
	CHECK(relativeTicks(65, RelativeMode::SignMagnitude) == -1);
	CHECK(relativeTicks(3, RelativeMode::SignMagnitude) == 3);

	Resolved r;
	r.kind = ControlKind::Relative;
	r.target = {Param::Hue, 1};
	Action up = actionFor(r, cc(1, 2));
	CHECK(up.type == ActionType::Step && near(up.value, 2 * 0.01 * 360));
	CHECK(actionFor(r, cc(1, 127)).value < 0);
	CHECK(actionFor(r, cc(1, 0)).type == ActionType::None);
	// Integer params move at least one unit per tick.
	r.target = {Param::GridWidth, 1};
	CHECK(near(actionFor(r, cc(1, 1)).value, 1.0));
}

static void testSoftTakeover()
{
	SoftTakeover soft(0.05);
	const std::string key = "opacity:1::0";

	// First touch far from the value: ignored until the fader gets close.
	CHECK(!soft.accept(key, 0.0, 0.8, 1.0));
	CHECK(soft.pending(key, 0.8, 1.0) && near(*soft.pending(key, 0.8, 1.0), 0.0));
	CHECK(!soft.accept(key, 0.5, 0.8, 1.0));
	CHECK(soft.accept(key, 0.78, 0.8, 1.0)); // within the threshold: picks up
	CHECK(!soft.pending(key, 0.78, 1.0));
	CHECK(soft.accept(key, 0.3, 0.78, 1.0)); // engaged: follows anywhere

	// Something else moves the value (a snapshot): disengage until it crosses.
	CHECK(!soft.accept(key, 0.35, 0.9, 1.0));
	CHECK(soft.pending(key, 0.9, 1.0).has_value());
	CHECK(soft.accept(key, 0.95, 0.9, 1.0)); // jumped across 0.9 between messages
	CHECK(soft.accept(key, 0.2, 0.95, 1.0));

	// Ranges other than 0..1 scale the threshold.
	SoftTakeover hue(0.05);
	CHECK(hue.accept("hue", 170, 180, 360));  // 10 of 360 is within 5%
	CHECK(!hue.accept("other", 0, 180, 360)); // 180 is not

	soft.reset();
	CHECK(!soft.pending(key, 0.0, 1.0));
}

static void testPortsAndParams()
{
	MidiConfig config = twoStrips();
	CHECK(portWanted(config, "MIDIIN2 (TEST CTL)"));
	CHECK(!portWanted(config, "Other Device"));
	config.ports = {"Other Device"};
	CHECK(portWanted(config, "Other Device") && !portWanted(config, "MIDIIN2 (TEST CTL)"));
	config.ports.clear();
	config.profile.portMatch.clear();
	CHECK(!portWanted(config, "Anything"));

	for (Param p : allParams()) {
		CHECK(paramFromKey(paramInfo(p).key) == p);
	}
	CHECK(!paramFromKey("nope"));
	CHECK(describe(Target{Param::Opacity, 3}) == "CH 3 opacity");
	CHECK(describe(Target{Param::MasterFilterValue, 0, "Scroll"}) == "Master: Scroll");
	CHECK(describe(Target{Param::RecallSnapshot, 0, "", 2}) == "Snapshot 2");
	CHECK(targetKey(Target{Param::Hue, 2}) != targetKey(Target{Param::Hue, 3}));
}

int main()
{
	testParse();
	testAddresses();
	testStripsFollowLinksAndBanks();
	testDirectBindingsWin();
	testAbsoluteScaling();
	testButtons();
	testRelativeEncoders();
	testSoftTakeover();
	testPortsAndParams();

	if (failures) {
		std::printf("%d check(s) failed\n", failures);
		return 1;
	}
	std::printf("all midi tests passed\n");
	return 0;
}
