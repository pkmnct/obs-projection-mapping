// Standalone tests for the Pro DJ Link core (no OBS, no framework). Packets
// are built by hand from the layouts in Deep Symmetry's analysis.

#include "core/prodj.hpp"
#include "core/tempo.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace pm::prodj;

static int failures = 0;

static void check(bool ok, const char *expr, int line)
{
	if (!ok) {
		std::printf("prodj-tests.cpp:%d: CHECK failed: %s\n", line, expr);
		++failures;
	}
}

#define CHECK(cond) check((cond), #cond, __LINE__)

static bool near(double a, double b, double eps = 1e-6)
{
	return std::abs(a - b) < eps;
}

constexpr uint64_t kSecond = 1'000'000'000ull;
constexpr uint64_t T0 = 1000 * kSecond;

static uint64_t ms(int milliseconds)
{
	return (uint64_t)milliseconds * 1'000'000ull;
}

// --- Packet builders ---------------------------------------------------------

using Bytes = std::vector<uint8_t>;

static Bytes header(size_t size, uint8_t type, size_t nameOffset, const char *name)
{
	Bytes p(size, 0);
	std::memcpy(p.data(), "Qspt1WmJOL", 10);
	p[0x0a] = type;
	std::memcpy(p.data() + nameOffset, name, std::strlen(name));
	return p;
}

static void put16(Bytes &p, size_t at, uint16_t v)
{
	p[at] = (uint8_t)(v >> 8);
	p[at + 1] = (uint8_t)v;
}

static void put32(Bytes &p, size_t at, uint32_t v)
{
	p[at] = (uint8_t)(v >> 24);
	p[at + 1] = (uint8_t)(v >> 16);
	p[at + 2] = (uint8_t)(v >> 8);
	p[at + 3] = (uint8_t)v;
}

// A beat packet as a CDJ broadcasts it: 0x60 bytes on port 50001.
static Bytes beatPacket(int device, const char *model, double trackBpm, uint32_t pitch, int beatInBar)
{
	Bytes p = header(0x60, 0x28, 0x0b, model);
	p[0x1f] = 0x01;
	p[0x20] = 0x00;
	p[0x21] = (uint8_t)device;
	put16(p, 0x22, 0x3c);
	put32(p, 0x24, 500); // next beat
	put32(p, 0x28, 1000);
	put32(p, 0x2c, 500);
	put32(p, 0x30, 2000);
	put32(p, 0x34, 2500);
	put32(p, 0x38, 4000);
	std::memset(p.data() + 0x3c, 0xff, 24);
	put32(p, 0x54, pitch);
	put16(p, 0x5a, (uint16_t)std::lround(trackBpm * 100.0));
	p[0x5c] = (uint8_t)beatInBar;
	p[0x5f] = (uint8_t)device;
	return p;
}

static Bytes keepAlivePacket(int device, const char *model)
{
	Bytes p = header(0x36, 0x06, 0x0c, model);
	p[0x20] = 0x01;
	p[0x21] = 0x02;
	put16(p, 0x22, 0x36);
	p[0x24] = (uint8_t)device;
	p[0x25] = 0x01;
	const uint8_t mac[6] = {0x00, 0xe0, 0x36, 0x01, 0x02, 0x03};
	std::memcpy(p.data() + 0x26, mac, 6);
	put32(p, 0x2c, 0xA9FE0102); // 169.254.1.2
	p[0x30] = 0x01;
	return p;
}

static Bytes onAirPacket(bool c1, bool c2, bool c3, bool c4)
{
	Bytes p = header(0x2d, 0x03, 0x0b, "DJM-900nxs2");
	p[0x1f] = 0x01;
	p[0x21] = 0x21;
	put16(p, 0x22, 0x09);
	p[0x24] = c1;
	p[0x25] = c2;
	p[0x26] = c3;
	p[0x27] = c4;
	return p;
}

enum Flag { Play = 0x40, Master = 0x20, Sync = 0x10, OnAirFlag = 0x08 };

// A CDJ status packet (nexus layout, 0xd4 bytes) on port 50002.
static Bytes statusPacket(int device, const char *model, int flags, double trackBpm, uint32_t pitch,
			  uint8_t playState = 0x03)
{
	Bytes p = header(0xd4, 0x0a, 0x0b, model);
	p[0x1f] = 0x01;
	p[0x20] = 0x03;
	p[0x21] = (uint8_t)device;
	put16(p, 0x22, 0xd4 - 0x24);
	p[0x24] = (uint8_t)device;
	p[0x7b] = playState;
	p[0x89] = (uint8_t)flags;
	put32(p, 0x8c, pitch);
	put16(p, 0x92, trackBpm > 0.0 ? (uint16_t)std::lround(trackBpm * 100.0) : 0xffff);
	put32(p, 0x98, pitch);
	p[0xa6] = 1;
	return p;
}

constexpr uint32_t kPitchZero = 0x100000;
constexpr uint32_t kPitchPlus8 = 0x100000 + 0x100000 * 8 / 100; // +8%

static std::optional<Event> feed(Network &net, uint16_t port, const Bytes &p, uint64_t ns)
{
	return net.receive(port, p.data(), p.size(), ns);
}

// --- Tests -------------------------------------------------------------------

static void testPitch()
{
	CHECK(near(pitchMultiplier(0x100000), 1.0));
	CHECK(near(pitchMultiplier(0x000000), 0.0));
	CHECK(near(pitchMultiplier(0x200000), 2.0));
	CHECK(near(pitchPercent(pitchMultiplier(0x0f3333)), -5.0, 0.01));
	CHECK(near(effectiveBpm(128.0, 1.08), 138.24));
	CHECK(isPlayer(1) && isPlayer(6) && !isPlayer(0) && !isPlayer(7) && !isPlayer(kMixerNumber));
}

static void testParseBeat()
{
	const Bytes p = beatPacket(2, "CDJ-3000", 128.0, kPitchPlus8, 3);
	const auto b = parseBeat(p.data(), p.size());
	CHECK(b.has_value());
	CHECK(b->device == 2);
	CHECK(b->name == "CDJ-3000");
	CHECK(near(b->trackBpm, 128.0));
	CHECK(near(b->pitch, 1.08, 1e-5));
	CHECK(near(b->bpm(), 138.24, 1e-3));
	CHECK(b->beatInBar == 3);
	CHECK(b->nextBeatMs == 500);

	// Odd BPMs keep their hundredths.
	const Bytes q = beatPacket(1, "XDJ-1000", 174.37, kPitchZero, 1);
	CHECK(near(parseBeat(q.data(), q.size())->trackBpm, 174.37));

	// Wrong magic, wrong type, short packets.
	Bytes bad = p;
	bad[0] = 'X';
	CHECK(!parseBeat(bad.data(), bad.size()));
	CHECK(!parseBeat(p.data(), p.size() - 1));
	CHECK(!parseBeat(p.data(), 5));
	CHECK(!parseBeat(nullptr, 0));
	const Bytes k = keepAlivePacket(1, "CDJ-2000NXS2");
	CHECK(!parseBeat(k.data(), k.size()));
}

static void testParseKeepAlive()
{
	const Bytes p = keepAlivePacket(3, "CDJ-2000NXS2");
	const auto k = parseKeepAlive(p.data(), p.size());
	CHECK(k.has_value());
	CHECK(k->device == 3);
	CHECK(k->name == "CDJ-2000NXS2");
	CHECK(k->mac[0] == 0x00 && k->mac[5] == 0x03);
	CHECK(k->ip == 0xA9FE0102);

	// Ours parses back the same.
	const auto mine = makeKeepAlive(7, "obs-projection-mapping-too-long", {1, 2, 3, 4, 5, 6}, 0xC0A80105);
	CHECK(mine.size() == 0x36);
	const auto m = parseKeepAlive(mine.data(), mine.size());
	CHECK(m.has_value());
	CHECK(m->device == 7);
	CHECK(m->name == "obs-projection-mapp"); // 19 characters and a terminator
	CHECK(m->mac[5] == 6);
	CHECK(m->ip == 0xC0A80105);
	CHECK(mine[0x21] == 0x02 && mine[0x23] == 0x36);
}

static void testParseOnAir()
{
	const Bytes p = onAirPacket(false, true, true, false);
	const auto o = parseOnAir(p.data(), p.size());
	CHECK(o.has_value());
	CHECK(o->device == kMixerNumber);
	CHECK(o->channels == 4);
	CHECK(!o->onAir[0] && o->onAir[1] && o->onAir[2] && !o->onAir[3]);

	Bytes six = onAirPacket(true, false, false, false);
	six[0x20] = 0x03;
	six.resize(0x35, 0);
	six[0x2e] = 1;
	const auto s = parseOnAir(six.data(), six.size());
	CHECK(s->channels == 6);
	CHECK(s->onAir[0] && !s->onAir[4] && s->onAir[5]);
}

static void testParseStatus()
{
	const Bytes p = statusPacket(4, "CDJ-2000NXS2", Play | Master | OnAirFlag, 125.5, kPitchPlus8);
	const auto s = parseStatus(p.data(), p.size());
	CHECK(s.has_value());
	CHECK(s->device == 4);
	CHECK(s->hasFlags);
	CHECK(s->playing && s->master && s->onAir && !s->sync);
	CHECK(near(*s->trackBpm, 125.5));
	CHECK(near(*s->bpm(), 125.5 * 1.08, 1e-3));

	// No track loaded.
	const Bytes empty = statusPacket(1, "CDJ-2000NXS2", 0x84, 0.0, kPitchZero, 0x00);
	CHECK(!parseStatus(empty.data(), empty.size())->bpm());

	// Pre-nexus players: no flags, the play state decides.
	const Bytes old = statusPacket(1, "CDJ-2000", 0x00, 120.0, kPitchZero, 0x04);
	CHECK(parseStatus(old.data(), old.size())->playing);
	const Bytes paused = statusPacket(1, "CDJ-2000", 0x00, 120.0, kPitchZero, 0x05);
	CHECK(!parseStatus(paused.data(), paused.size())->playing);

	CHECK(!parseStatus(p.data(), 0xcf));
}

static void testFollowPlaying()
{
	Network net;
	CHECK(net.followed(T0) == 0);

	feed(net, kAnnouncePort, keepAlivePacket(1, "CDJ-3000"), T0);
	feed(net, kAnnouncePort, keepAlivePacket(2, "CDJ-3000"), T0);
	CHECK(net.deviceCount(T0) == 2);
	CHECK(net.followed(T0) == 0); // nothing plays

	// Player 2 plays: its beats are reported.
	auto e = feed(net, kBeatPort, beatPacket(2, "CDJ-3000", 128.0, kPitchPlus8, 1), T0 + ms(100));
	CHECK(e.has_value());
	CHECK(e->player == 2);
	CHECK(e->beat);
	CHECK(near(*e->bpm, 138.24, 1e-3));
	CHECK(e->beatInBar == 0);
	Reason reason;
	CHECK(net.followed(T0 + ms(100), &reason) == 2);
	CHECK(reason == Reason::Playing);

	// Player 1 starts too: the followed player sticks, player 1's beats are
	// ignored.
	CHECK(!feed(net, kBeatPort, beatPacket(1, "CDJ-3000", 120.0, kPitchZero, 3), T0 + ms(200)));
	e = feed(net, kBeatPort, beatPacket(2, "CDJ-3000", 128.0, kPitchPlus8, 2), T0 + ms(530));
	CHECK(e && e->beatInBar == 1);

	// Player 2 stops (no more beats): player 1 takes over.
	uint64_t t = T0 + ms(530);
	for (int i = 0; i < 6; ++i) {
		t += ms(500);
		e = feed(net, kBeatPort, beatPacket(1, "CDJ-3000", 120.0, kPitchZero, 1 + i % 4), t);
	}
	CHECK(e && e->player == 1);
	CHECK(near(*e->bpm, 120.0));

	// The mixer's metronome is never followed.
	CHECK(!feed(net, kBeatPort, beatPacket(kMixerNumber, "DJM-900nxs2", 99.0, kPitchZero, 1), t));
	CHECK(net.player(kMixerNumber) == nullptr);
	CHECK(net.player(1)->model == "CDJ-3000");

	// Everything stops.
	CHECK(net.followed(t + 3 * kSecond) == 0);
}

static void testFollowOnAir()
{
	Network net;
	feed(net, kBeatPort, beatPacket(1, "CDJ-3000", 120.0, kPitchZero, 1), T0);
	CHECK(net.followed(T0) == 1);
	feed(net, kBeatPort, beatPacket(2, "CDJ-3000", 126.0, kPitchZero, 1), T0 + ms(10));

	// The mixer says channel 2 is up: player 2 wins over a merely playing 1.
	feed(net, kBeatPort, onAirPacket(false, true, false, false), T0 + ms(20));
	Reason reason;
	CHECK(net.followed(T0 + ms(30), &reason) == 2);
	CHECK(reason == Reason::OnAir);
	CHECK(!feed(net, kBeatPort, beatPacket(1, "CDJ-3000", 120.0, kPitchZero, 2), T0 + ms(500)));
	CHECK(feed(net, kBeatPort, beatPacket(2, "CDJ-3000", 126.0, kPitchZero, 2), T0 + ms(480)).has_value());

	// An on-air deck that doesn't play is not followed.
	feed(net, kBeatPort, onAirPacket(false, false, true, false), T0 + ms(600));
	CHECK(net.followed(T0 + ms(600), &reason) != 3);
}

static void testFollowMaster()
{
	Network net;
	uint64_t t = T0;
	// Three decks play; 3 is on air, 2 is master.
	feed(net, kStatusPort, statusPacket(1, "CDJ-3000", Play, 120.0, kPitchZero), t);
	feed(net, kStatusPort, statusPacket(2, "CDJ-3000", Play | Master, 124.0, kPitchZero), t);
	feed(net, kStatusPort, statusPacket(3, "CDJ-3000", Play | OnAirFlag, 128.0, kPitchZero), t);
	CHECK(net.hasStatus(t));
	Reason reason;
	CHECK(net.followed(t, &reason) == 2);
	CHECK(reason == Reason::Master);

	// Status between beats updates the tempo (the pitch fader moved).
	auto e = feed(net, kStatusPort, statusPacket(2, "CDJ-3000", Play | Master, 124.0, kPitchPlus8), t + ms(200));
	CHECK(e && !e->beat && e->playing);
	CHECK(near(*e->bpm, 124.0 * 1.08, 1e-3));
	e = feed(net, kBeatPort, beatPacket(2, "CDJ-3000", 124.0, kPitchPlus8, 4), t + ms(250));
	CHECK(e && e->beat && e->beatInBar == 3);

	// Master hands off to 1.
	t += ms(400);
	feed(net, kStatusPort, statusPacket(1, "CDJ-3000", Play | Master, 120.0, kPitchZero), t);
	feed(net, kStatusPort, statusPacket(2, "CDJ-3000", Play, 124.0, kPitchPlus8), t);
	CHECK(net.followed(t) == 1);

	// The master stops: reported once, then the on-air deck takes over.
	t += ms(200);
	e = feed(net, kStatusPort, statusPacket(1, "CDJ-3000", Master, 120.0, kPitchZero, 0x05), t);
	CHECK(net.followed(t, &reason) == 3);
	CHECK(reason == Reason::OnAir);
	CHECK(!e); // 1 is no longer followed when its packet is judged

	// Status stops (left the network as a virtual player): beats still work.
	t += 2 * kSecond;
	CHECK(!net.hasStatus(t));
	e = feed(net, kBeatPort, beatPacket(3, "CDJ-3000", 128.0, kPitchZero, 1), t);
	CHECK(e && e->player == 3);
}

static void testStopReport()
{
	Network net;
	net.setFixedPlayer(1);
	feed(net, kStatusPort, statusPacket(1, "CDJ-3000", Play, 120.0, kPitchZero), T0);
	auto e = feed(net, kStatusPort, statusPacket(1, "CDJ-3000", 0x84, 120.0, kPitchZero, 0x05), T0 + ms(200));
	CHECK(e && !e->playing);
	// Only once.
	CHECK(!feed(net, kStatusPort, statusPacket(1, "CDJ-3000", 0x84, 120.0, kPitchZero, 0x05), T0 + ms(400)));
}

static void testFixedPlayer()
{
	Network net;
	net.setFixedPlayer(3);
	Reason reason;
	CHECK(net.followed(T0, &reason) == 3);
	CHECK(reason == Reason::Fixed);
	feed(net, kStatusPort, statusPacket(1, "CDJ-3000", Play | Master, 120.0, kPitchZero), T0);
	CHECK(!feed(net, kBeatPort, beatPacket(1, "CDJ-3000", 120.0, kPitchZero, 1), T0));
	auto e = feed(net, kBeatPort, beatPacket(3, "CDJ-850", 90.0, 0x0e6666, 2), T0 + ms(10));
	CHECK(e && e->player == 3);
	CHECK(near(*e->bpm, 90.0 * 0.9, 1e-3));
	net.setFixedPlayer(std::nullopt);
	CHECK(net.followed(T0 + ms(20)) == 1); // master
}

static void testGarbage()
{
	Network net;
	const uint8_t junk[200] = {};
	CHECK(!net.receive(kBeatPort, junk, sizeof junk, T0));
	CHECK(!net.receive(kStatusPort, junk, 3, T0));
	// A beat packet on the wrong port is not a beat.
	const Bytes b = beatPacket(1, "CDJ-3000", 120.0, kPitchZero, 1);
	CHECK(!feed(net, kStatusPort, b, T0));
	CHECK(!feed(net, kAnnouncePort, b, T0));
	// Device 0 and players past 6.
	CHECK(!feed(net, kBeatPort, beatPacket(0, "x", 120.0, kPitchZero, 1), T0));
	CHECK(!feed(net, kBeatPort, beatPacket(9, "x", 120.0, kPitchZero, 1), T0));
	CHECK(net.followed(T0) == 0);
}

// Events become tempo observations the way the plugin's input reports them.
static void testDrivesEngine()
{
	using namespace pm::tempo;
	Network net;
	Engine engine;
	const double bpm = 128.0 * 1.08;
	const double beatNs = 60.0 / bpm * 1e9;
	for (int i = 0; i < 8; ++i) {
		const uint64_t t = T0 + (uint64_t)(i * beatNs);
		const auto e = feed(net, kBeatPort, beatPacket(2, "CDJ-3000", 128.0, kPitchPlus8, 1 + i % 4), t);
		CHECK(e.has_value());
		Observation o;
		o.ns = t;
		o.bpm = e->bpm;
		o.beat = e->beat;
		o.beatInBar = e->beatInBar;
		o.playing = e->playing;
		engine.observe(Source::ProDjLink, o);
	}
	const uint64_t last = T0 + (uint64_t)(7 * beatNs);
	CHECK(engine.active(last) == Source::ProDjLink);
	// Half a beat after the eighth beat: beat 4 of its bar.
	const Snapshot s = engine.snapshot(last + (uint64_t)(beatNs / 2));
	CHECK(near(s.bpm, bpm, 0.01));
	CHECK(s.beatInBar() == 3);
	CHECK(near(s.beatPhase(), 0.5, 0.02));
}

int main()
{
	testPitch();
	testParseBeat();
	testParseKeepAlive();
	testParseOnAir();
	testParseStatus();
	testFollowPlaying();
	testFollowOnAir();
	testFollowMaster();
	testStopReport();
	testFixedPlayer();
	testGarbage();
	testDrivesEngine();

	if (failures) {
		std::printf("%d check(s) failed\n", failures);
		return 1;
	}
	std::printf("all prodj tests passed\n");
	return 0;
}
