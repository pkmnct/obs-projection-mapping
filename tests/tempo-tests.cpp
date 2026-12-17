// Standalone tests for the tempo core (no OBS, no framework).

#include "core/tempo.hpp"

#include <cmath>
#include <cstdio>

using namespace pm::tempo;

static int failures = 0;

static void check(bool ok, const char *expr, int line)
{
	if (!ok) {
		std::printf("tempo-tests.cpp:%d: CHECK failed: %s\n", line, expr);
		++failures;
	}
}

#define CHECK(cond) check((cond), #cond, __LINE__)

static bool near(double a, double b, double eps = 1e-6)
{
	return std::abs(a - b) < eps;
}

constexpr uint64_t kSecond = 1'000'000'000ull;

static uint64_t ms(double milliseconds)
{
	return (uint64_t)std::llround(milliseconds * 1e6);
}

// A start time well away from zero, like os_gettime_ns.
constexpr uint64_t T0 = 1000 * kSecond;

static void testTimeline()
{
	Timeline t;
	t.setBeat(0.0, T0);
	CHECK(near(t.beatAt(T0), 0.0));
	CHECK(near(t.beatAt(T0 + kSecond), 2.0)); // 120 bpm
	CHECK(near(t.beatAt(T0 - kSecond), -2.0));
	CHECK(t.timeOfBeat(4.0) == T0 + 2 * kSecond);

	// Tempo changes keep the beat continuous.
	t.setBpm(60.0, T0 + kSecond);
	CHECK(near(t.beatAt(T0 + kSecond), 2.0));
	CHECK(near(t.beatAt(T0 + 2 * kSecond), 3.0));

	t.setBpm(5.0, T0);
	CHECK(near(t.bpm(), kMinBpm));
	t.setBpm(NAN, T0);
	CHECK(near(t.bpm(), kDefaultBpm));

	t.setQuantum(0);
	CHECK(t.quantum() == 1);
	t.setQuantum(99);
	CHECK(t.quantum() == kMaxQuantum);
}

static void testAlignBeat()
{
	Timeline t;
	t.setBeat(0.0, T0);
	// Heard a beat 10 ms late at beat ~3: timeline is at 3.02.
	const uint64_t at = T0 + ms(1510);
	double error = t.alignBeat(at, std::nullopt, 0.5, 0.2);
	CHECK(near(error, -0.02));
	CHECK(near(t.beatAt(at), 3.01)); // half the error corrected

	// Bar position known: beat 3 is position 3 of bar 0, but the source
	// says it is beat 1 of a bar (position 0) -> nearest such beat is 4.
	t.setBeat(3.0, at);
	error = t.alignBeat(at, 0, 0.5, 0.2);
	CHECK(near(error, 1.0));
	CHECK(near(t.beatAt(at), 4.0)); // over the snap: jumps

	// Negative positions wrap.
	t.setBeat(6.0, at);
	t.alignBeat(at, -1, 1.0, 0.0);
	CHECK(near(t.beatAt(at), 7.0));
}

static void testTapTempo()
{
	TapTempo tap;
	CHECK(!tap.tap(T0));
	CHECK(tap.count() == 1);
	auto bpm = tap.tap(T0 + ms(500));
	CHECK(bpm && near(*bpm, 120.0));
	bpm = tap.tap(T0 + ms(1000));
	CHECK(bpm && near(*bpm, 120.0));
	CHECK(tap.count() == 3);

	// A much slower interval starts a new series from the previous tap.
	bpm = tap.tap(T0 + ms(2000));
	CHECK(bpm && near(*bpm, 60.0));
	CHECK(tap.count() == 2);

	// A long pause starts over.
	CHECK(!tap.tap(T0 + ms(5000)));
	CHECK(tap.count() == 1);

	// Averages over the series.
	tap.reset();
	tap.tap(T0);
	tap.tap(T0 + ms(490));
	bpm = tap.tap(T0 + ms(1000));
	CHECK(bpm && near(*bpm, 120.0));
}

static void testEngineInternalAndTap()
{
	Engine e;
	CHECK(e.active(T0) == Source::Internal);
	e.setInternalBpm(100.0, T0);
	CHECK(near(e.snapshot(T0).bpm, 100.0));

	// Taps at 128 bpm; the first tap is beat 1 of the bar.
	const double interval = 60000.0 / 128.0;
	for (int i = 0; i < 5; ++i) {
		e.tap(T0 + ms(interval * i));
	}
	const uint64_t last = T0 + ms(interval * 4);
	Snapshot s = e.snapshot(last);
	CHECK(near(s.bpm, 128.0, 1e-3));
	CHECK(s.beatInBar() == 0); // fifth tap = beat 1 of the next bar
	CHECK(near(s.beatPhase(), 0.0, 1e-6));
	CHECK(near(e.internalBpm(), 128.0, 1e-3));
}

static void testEngineFollowsExternal()
{
	Engine e;
	// MIDI clock-like beats at 125 bpm, no bar information.
	const double interval = 60000.0 / 125.0;
	for (int i = 0; i < 8; ++i) {
		Observation o;
		o.ns = T0 + ms(interval * i + 7.0); // fixed 7 ms offset from timeline
		o.bpm = 125.0;
		o.beat = true;
		e.observe(Source::MidiClock, o);
	}
	const uint64_t lastBeat = T0 + ms(interval * 7 + 7.0);
	CHECK(e.active(lastBeat) == Source::MidiClock);
	Snapshot s = e.snapshot(lastBeat);
	CHECK(near(s.bpm, 125.0));
	CHECK(s.source == Source::MidiClock);
	// Phase converged onto the beats.
	CHECK(std::abs(s.beatPhase() - std::round(s.beatPhase())) < 0.01);

	// Pro DJ Link outranks MIDI clock in auto mode and knows the bar.
	Observation dj;
	dj.ns = lastBeat + ms(100);
	dj.bpm = 126.0;
	dj.beat = true;
	dj.beatInBar = 2;
	e.observe(Source::ProDjLink, dj);
	CHECK(e.active(dj.ns) == Source::ProDjLink);
	s = e.snapshot(dj.ns);
	CHECK(s.beatInBar() == 2);
	CHECK(near(s.beatPhase(), 0.0, 1e-6));
	CHECK(near(s.bpm, 126.0));

	// A lower-priority input no longer moves the timeline.
	Observation clock;
	clock.ns = dj.ns + ms(10);
	clock.bpm = 90.0;
	e.observe(Source::MidiClock, clock);
	CHECK(near(e.snapshot(clock.ns).bpm, 126.0));
	CHECK(near(e.status(Source::MidiClock).bpm, 90.0));

	// Inputs time out; the internal tempo carries on at the last tempo.
	const uint64_t later = dj.ns + 3 * kSecond;
	CHECK(e.active(later) == Source::Internal);
	CHECK(near(e.snapshot(later).bpm, 126.0));
	CHECK(near(e.internalBpm(), 126.0));

	// A fixed mode ignores other inputs.
	e.setMode(Source::AbletonLink);
	Observation dj2 = dj;
	dj2.ns = later;
	dj2.bpm = 140.0;
	e.observe(Source::ProDjLink, dj2);
	CHECK(e.active(later) == Source::Internal);
	CHECK(near(e.snapshot(later).bpm, 126.0));

	// Link sets the timeline exactly.
	Observation link;
	link.ns = later;
	link.bpm = 130.0;
	link.timelineBeat = 17.25;
	e.observe(Source::AbletonLink, link);
	s = e.snapshot(later);
	CHECK(s.source == Source::AbletonLink);
	CHECK(near(s.beat, 17.25));
	CHECK(near(s.bpm, 130.0));
}

static void testTapWhileExternal()
{
	Engine e;
	Observation o;
	o.ns = T0;
	o.bpm = 120.0;
	o.beat = true;
	e.observe(Source::MidiClock, o);
	// Timeline at beat 1.0 after 500 ms; tap there marks beat 1 of the bar
	// without changing the external tempo.
	e.tap(T0 + ms(500));
	Snapshot s = e.snapshot(T0 + ms(500));
	CHECK(s.beatInBar() == 0);
	CHECK(near(s.bpm, 120.0));
}

static void testResyncAndNudge()
{
	Engine e;
	e.resync(T0 + ms(1234));
	Snapshot s = e.snapshot(T0 + ms(1234));
	CHECK(s.beatInBar() == 0);
	CHECK(near(s.beatPhase(), 0.0));
	e.nudge(0.25);
	CHECK(near(e.snapshot(T0 + ms(1234)).beatPhase(), 0.25));
	CHECK(near(s.barPhase(), 0.0));
}

static void testQuantize()
{
	CHECK(near(nextBoundary(3.2, 4.0), 4.0));
	CHECK(near(nextBoundary(4.0, 4.0), 4.0));
	CHECK(near(nextBoundary(3.9999999, 4.0), 4.0));
	CHECK(near(nextBoundary(-0.5, 1.0), 0.0));
	CHECK(crossed(3.9, 4.0, 4.0));
	CHECK(!crossed(4.0, 4.5, 4.0));
	CHECK(crossed(3.0, 9.0, 4.0));
	CHECK(!crossed(5.0, 4.0, 4.0)); // backwards (phase correction)
	CHECK(crossed(-0.1, 0.0, 1.0));
}

static void testLfo()
{
	Lfo lfo;
	lfo.shape = Shape::Sine;
	CHECK(near(lfoValue(lfo, 0.0), 0.0));
	CHECK(near(lfoValue(lfo, 0.5), 1.0));
	CHECK(near(lfoValue(lfo, 7.0), 0.0));

	lfo.shape = Shape::Triangle;
	lfo.periodBeats = 2.0;
	CHECK(near(lfoValue(lfo, 0.5), 0.5));
	CHECK(near(lfoValue(lfo, 1.0), 1.0));
	CHECK(near(lfoValue(lfo, -0.5), 0.5));

	lfo.shape = Shape::SawUp;
	lfo.periodBeats = 1.0;
	lfo.phase = 0.25;
	CHECK(near(lfoValue(lfo, 0.0), 0.25));

	lfo.phase = 0.0;
	lfo.shape = Shape::Square;
	lfo.width = 0.25;
	CHECK(near(lfoValue(lfo, 0.1), 1.0));
	CHECK(near(lfoValue(lfo, 0.3), 0.0));

	lfo.shape = Shape::Pulse;
	CHECK(near(lfoValue(lfo, 0.0), 1.0));
	CHECK(lfoValue(lfo, 0.1) < 1.0);
	CHECK(near(lfoValue(lfo, 0.5), 0.0));

	lfo.shape = Shape::Random;
	const double a = lfoValue(lfo, 0.1);
	CHECK(near(lfoValue(lfo, 0.9), a)); // held for the period
	CHECK(a >= 0.0 && a < 1.0);
	bool changes = false;
	for (int i = 1; i < 8; ++i) {
		changes = changes || !near(lfoValue(lfo, i + 0.1), a);
	}
	CHECK(changes);

	lfo.shape = Shape::SmoothRandom;
	CHECK(near(lfoValue(lfo, 2.0), lfoValue({Shape::Random, 1.0, 0.0, 0.5, 0}, 2.5)));

	for (int i = 0; i < kShapeCount; ++i) {
		CHECK(shapeFromKey(shapeKey((Shape)i)) == (Shape)i);
	}
	for (int i = 0; i < kSourceCount; ++i) {
		CHECK(sourceFromKey(sourceKey((Source)i)) == (Source)i);
	}
	CHECK(!shapeFromKey("nope"));
}

static void testClips()
{
	LoopSpec spec;
	spec.duration = 10.0;
	CHECK(near(loopBeats(spec), 0.0)); // no tempo
	CHECK(!lockedPosition(spec, 0.0, 0.0));

	spec.clipBpm = 120.0; // 10 s = 20 beats
	CHECK(near(loopBeats(spec), 20.0));
	CHECK(near(*lockedPosition(spec, 0.0, 0.0), 0.0));
	CHECK(near(*lockedPosition(spec, 10.0, 0.0), 5.0));
	CHECK(near(*lockedPosition(spec, 20.0, 0.0), 0.0));
	CHECK(near(*lockedPosition(spec, 25.0, 4.0), 0.5));
	CHECK(near(*lockedPosition(spec, -2.0, 0.0), 9.0));

	// Loop points and a downbeat inside the loop.
	spec.loopStart = 1.0;
	spec.loopEnd = 9.0; // 8 s = 16 beats
	spec.downbeat = 1.5;
	CHECK(near(loopBeats(spec), 16.0));
	CHECK(near(*lockedPosition(spec, 0.0, 0.0), 1.5));
	CHECK(near(*lockedPosition(spec, 15.0, 0.0), 1.0)); // wrapped
	CHECK(near(*lockedPosition(spec, 16.0, 0.0), 1.5));

	// Loop length rounds to whole beats; explicit beats win.
	LoopSpec odd;
	odd.clipBpm = 100.0;
	odd.duration = 10.5; // 17.5 beats
	CHECK(near(loopBeats(odd), 18.0));
	odd.loopBeats = 16.0;
	CHECK(near(loopBeats(odd), 16.0));
	CHECK(near(*lockedPosition(odd, 8.0, 0.0), 5.25));

	CHECK(near(speedRatio(128.0, 120.0), 128.0 / 120.0));
	CHECK(near(speedRatio(128.0, 0.0, 2.0), 2.0));
	CHECK(near(speedRatio(999.0, 20.0), 8.0));
	CHECK(near(speedRatio(120.0, 120.0, 0.0), 0.1));
}

int main()
{
	testTimeline();
	testAlignBeat();
	testTapTempo();
	testEngineInternalAndTap();
	testEngineFollowsExternal();
	testTapWhileExternal();
	testResyncAndNudge();
	testQuantize();
	testLfo();
	testClips();
	if (failures) {
		std::printf("%d failure(s)\n", failures);
		return 1;
	}
	std::printf("tempo-tests: all passed\n");
	return 0;
}
