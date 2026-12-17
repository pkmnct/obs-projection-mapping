// Standalone tests for the MIDI clock tracker (no OBS, no framework).

#include "core/midi-clock.hpp"

#include <cmath>
#include <cstdio>
#include <vector>

using namespace pm::tempo;

static int failures = 0;

static void check(bool ok, const char *expr, int line)
{
	if (!ok) {
		std::printf("midi-clock-tests.cpp:%d: CHECK failed: %s\n", line, expr);
		++failures;
	}
}

#define CHECK(cond) check((cond), #cond, __LINE__)

static bool near(double a, double b, double eps = 1e-6)
{
	return std::abs(a - b) < eps;
}

constexpr uint64_t kSecond = 1'000'000'000ull;

// A start time well away from zero, like os_gettime_ns.
constexpr uint64_t T0 = 1000 * kSecond;

static const uint8_t kClock[] = {0xF8};
static const uint8_t kStart[] = {0xFA};
static const uint8_t kContinue[] = {0xFB};
static const uint8_t kStop[] = {0xFC};

static double pulseSeconds(double bpm)
{
	return 60.0 / (bpm * MidiClock::kPulsesPerBeat);
}

// Deterministic jitter in [-amount, amount] seconds.
class Jitter {
public:
	explicit Jitter(double amount) : amount_(amount) {}
	double next()
	{
		state_ = state_ * 1664525u + 1013904223u;
		return ((double)(state_ >> 8) / (double)(1u << 24) * 2.0 - 1.0) * amount_;
	}

private:
	double amount_;
	uint32_t state_ = 12345;
};

// Sends clocks at `bpm` from `start` (seconds after T0), with arrival
// jitter, and returns what the tracker reported.
struct Fed {
	uint64_t sent; // the true pulse time
	std::optional<Observation> observation;
};

static std::vector<Fed> sendClocks(MidiClock &clock, int count, double bpm, double &at, Jitter *jitter = nullptr)
{
	std::vector<Fed> result;
	for (int i = 0; i < count; ++i) {
		const uint64_t sent = T0 + (uint64_t)std::llround(at * 1e9);
		const double late = jitter ? std::abs(jitter->next()) : 0.0; // jitter only delays
		const uint64_t received = sent + (uint64_t)std::llround(late * 1e9);
		result.push_back({sent, clock.feed(kClock, received)});
		at += pulseSeconds(bpm);
	}
	return result;
}

static int beats(const std::vector<Fed> &fed)
{
	int n = 0;
	for (const Fed &f : fed) {
		n += f.observation && f.observation->beat ? 1 : 0;
	}
	return n;
}

static void testSteadyClock()
{
	MidiClock clock;
	double at = 0.0;
	CHECK(!clock.feed(kClock, T0)); // one pulse says nothing
	at += pulseSeconds(120.0);
	auto fed = sendClocks(clock, 10, 120.0, at);
	CHECK(!fed.back().observation); // 11 pulses: no tempo yet
	fed = sendClocks(clock, 1, 120.0, at);
	CHECK(fed.back().observation && near(*fed.back().observation->bpm, 120.0, 1e-6));
	CHECK(clock.playing());

	// Without start the bar position is unknown, but beats come every 24.
	fed = sendClocks(clock, 96, 120.0, at);
	CHECK(beats(fed) == 4);
	for (const Fed &f : fed) {
		CHECK(f.observation.has_value());
		if (f.observation && f.observation->beat) {
			CHECK(!f.observation->beatInBar);
			CHECK(std::abs((double)f.observation->ns - (double)f.sent) <= 2.0);
		}
	}
	CHECK(!clock.position());
}

static void testStartAndBars()
{
	MidiClock clock;
	double at = 0.0;
	// Clock runs before start (mixers send it all the time).
	sendClocks(clock, 30, 100.0, at);
	clock.feed(kStart, T0 + (uint64_t)(at * 1e9) - 1000);
	auto fed = sendClocks(clock, 24 * 5 + 1, 100.0, at);
	// The first clock after start is beat 1 of bar 1.
	CHECK(fed[0].observation && fed[0].observation->beat && fed[0].observation->beatInBar == 0);
	CHECK(fed[1].observation && !fed[1].observation->beat);
	CHECK(fed[24].observation && fed[24].observation->beatInBar == 1);
	CHECK(fed[72].observation && fed[72].observation->beatInBar == 3);
	CHECK(fed[96].observation && fed[96].observation->beatInBar == 0);
	CHECK(fed[120].observation && fed[120].observation->beatInBar == 1);
	CHECK(beats(fed) == 6);

	// Three beats to a bar.
	MidiClock waltz;
	waltz.setBeatsPerBar(3);
	at = 0.0;
	waltz.feed(kStart, T0);
	fed = sendClocks(waltz, 24 * 3 + 1, 100.0, at);
	CHECK(fed[72].observation && fed[72].observation->beatInBar == 0);
}

static void testStopContinueAndSongPosition()
{
	MidiClock clock;
	double at = 0.0;
	clock.feed(kStart, T0);
	sendClocks(clock, 36, 120.0, at); // a beat and a half

	auto stopped = clock.feed(kStop, T0 + (uint64_t)(at * 1e9));
	CHECK(stopped && !stopped->playing && stopped->bpm && near(*stopped->bpm, 120.0, 1e-6));
	CHECK(!clock.playing());

	// The clock keeps running while stopped: tempo, no beats, no movement.
	auto fed = sendClocks(clock, 48, 120.0, at);
	CHECK(beats(fed) == 0);
	CHECK(fed.back().observation && !fed.back().observation->playing);
	CHECK(clock.position() == 36);

	// Continue: 12 pulses to the next beat, which is the bar's third.
	clock.feed(kContinue, T0 + (uint64_t)(at * 1e9));
	fed = sendClocks(clock, 13, 120.0, at);
	CHECK(fed[0].observation && !fed[0].observation->beat && fed[0].observation->playing);
	CHECK(fed[12].observation && fed[12].observation->beat && fed[12].observation->beatInBar == 2);

	// Song position: 20 sixteenths = bar 2, beat 2 (beatInBar 1).
	clock.feed(kStop, T0 + (uint64_t)(at * 1e9));
	const uint8_t spp[] = {0xF2, 20, 0};
	clock.feed(spp, T0 + (uint64_t)(at * 1e9));
	CHECK(clock.position() == 120);
	clock.feed(kContinue, T0 + (uint64_t)(at * 1e9));
	fed = sendClocks(clock, 1, 120.0, at);
	CHECK(fed[0].observation && fed[0].observation->beat && fed[0].observation->beatInBar == 1);

	// The 14-bit value: LSB first.
	const uint8_t far[] = {0xF2, 0x00, 0x01}; // 128 sixteenths
	clock.feed(far, T0);
	CHECK(clock.position() == 128 * 6);

	// A song position alone also makes the bar position known.
	MidiClock joined;
	at = 0.0;
	const uint8_t offbeat[] = {0xF2, 2, 0}; // an eighth into the song
	joined.feed(offbeat, T0);
	fed = sendClocks(joined, 25, 120.0, at);
	CHECK(beats(fed) == 1);
	CHECK(fed[12].observation && fed[12].observation->beat && fed[12].observation->beatInBar == 1);
}

static void testJitter()
{
	// WinMM delivers pulses up to a couple of milliseconds late.
	MidiClock clock;
	Jitter jitter(0.002);
	double at = 0.0;
	clock.feed(kStart, T0);
	auto fed = sendClocks(clock, 24 * 4, 128.0, at, &jitter); // settle over 4 beats
	fed = sendClocks(clock, 24 * 32, 128.0, at, &jitter);
	double worstBpm = 0.0, worstBeat = 0.0;
	for (const Fed &f : fed) {
		CHECK(f.observation.has_value());
		if (!f.observation) {
			continue;
		}
		worstBpm = std::max(worstBpm, std::abs(*f.observation->bpm - 128.0));
		if (f.observation->beat) {
			worstBeat = std::max(worstBeat, std::abs((double)f.observation->ns - (double)f.sent) / 1e9);
		}
	}
	// Steady to a tenth of a BPM, and beats placed better than the jitter.
	CHECK(worstBpm < 0.1);
	CHECK(worstBeat < 0.002);
	CHECK(beats(fed) == 32);
	std::printf("jitter 2 ms at 128 BPM: worst %.3f BPM off, beats within %.2f ms\n", worstBpm, worstBeat * 1e3);
}

static void testTempoChange()
{
	for (double amount : {0.0, 0.002}) {
		MidiClock clock;
		Jitter jitter(amount);
		double at = 0.0;
		sendClocks(clock, 24 * 8, 120.0, at, &jitter);
		CHECK(near(*clock.bpm(), 120.0, 0.1));

		// A jump to 126: followed within two beats.
		auto fed = sendClocks(clock, 24 * 2, 126.0, at, &jitter);
		CHECK(near(*fed.back().observation->bpm, 126.0, 0.2));
		fed = sendClocks(clock, 24 * 8, 126.0, at, &jitter);
		for (const Fed &f : fed) {
			CHECK(near(*f.observation->bpm, 126.0, 0.15));
		}

		// Down to 90.
		fed = sendClocks(clock, 24 * 2, 90.0, at, &jitter);
		CHECK(near(*fed.back().observation->bpm, 90.0, 0.2));

		// A slow ramp (a pitch fader) is followed, a little behind.
		double bpm = 90.0;
		for (int i = 0; i < 24 * 16; ++i) {
			bpm += 0.01;
			sendClocks(clock, 1, bpm, at, &jitter);
		}
		CHECK(near(*clock.bpm(), bpm, 0.5));
	}
}

static void testGap()
{
	MidiClock clock;
	double at = 0.0;
	sendClocks(clock, 50, 120.0, at);
	CHECK(near(*clock.bpm(), 120.0, 1e-6));

	// The clock stops for a second and comes back at another tempo, with
	// no transport messages: nothing of the old tempo remains, and the
	// beat count starts again on the first new clock.
	at += 1.0;
	auto fed = sendClocks(clock, 12, 140.0, at);
	CHECK(!fed[0].observation);
	CHECK(fed[11].observation && near(*fed[11].observation->bpm, 140.0, 1e-6));
	fed = sendClocks(clock, 13, 140.0, at);
	CHECK(fed[12].observation && fed[12].observation->beat); // pulse 24 since the gap
}

static void testIgnoresOthers()
{
	MidiClock clock;
	const uint8_t note[] = {0x90, 60, 100};
	const uint8_t sensing[] = {0xFE};
	const uint8_t shortSpp[] = {0xF2, 4};
	CHECK(!clock.feed(note, T0));
	CHECK(!clock.feed(sensing, T0));
	CHECK(!clock.feed(shortSpp, T0));
	CHECK(!clock.feed({}, T0));
	CHECK(!clock.position());
	// Stop before any clock reports nothing.
	CHECK(!clock.feed(kStop, T0));

	// Reset forgets tempo, position and transport.
	double at = 0.0;
	clock.feed(kStart, T0);
	sendClocks(clock, 30, 120.0, at);
	clock.reset();
	CHECK(!clock.bpm());
	CHECK(!clock.position());
	CHECK(clock.playing());
	CHECK(!clock.receiving());
}

static void testDrivesEngine()
{
	// The engine follows the clock: tempo, and beat 1 where start put it.
	Engine engine;
	MidiClock clock;
	double at = 0.0;
	Jitter jitter(0.0015);
	clock.feed(kStart, T0);
	std::vector<Fed> fed = sendClocks(clock, 24 * 16, 132.0, at, &jitter);
	for (const Fed &f : fed) {
		if (f.observation) {
			engine.observe(Source::MidiClock, *f.observation);
		}
	}
	const uint64_t last = fed.back().sent;
	CHECK(engine.active(last) == Source::MidiClock);
	const Snapshot snap = engine.snapshot(last);
	CHECK(near(snap.bpm, 132.0, 0.1));
	// The last pulse is 383 since start: one pulse before a bar's first
	// beat (16 beats in).
	CHECK(snap.beatInBar() == 3);
	CHECK(near(snap.beatPhase(), 1.0 - 1.0 / 24.0, 0.05));
}

int main()
{
	testSteadyClock();
	testStartAndBars();
	testStopContinueAndSongPosition();
	testJitter();
	testTempoChange();
	testGap();
	testIgnoresOthers();
	testDrivesEngine();
	if (failures) {
		std::printf("%d failure(s)\n", failures);
		return 1;
	}
	std::printf("midi-clock-tests: all passed\n");
	return 0;
}
