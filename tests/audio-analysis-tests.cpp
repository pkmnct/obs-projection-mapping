// Standalone tests for audio analysis (no OBS, no framework): band levels
// of synthetic tones, envelopes, onsets and shaping.

#include "core/audio-analysis.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <numbers>
#include <vector>

using namespace pm::audio;

static int failures = 0;

static void check(bool ok, const char *expr, int line)
{
	if (!ok) {
		std::printf("audio-analysis-tests.cpp:%d: CHECK failed: %s\n", line, expr);
		++failures;
	}
}

#define CHECK(cond) check((cond), #cond, __LINE__)
#define NEAR(a, b, tol) check(std::abs((a) - (b)) <= (tol), #a " ~ " #b, __LINE__)

constexpr double kRate = 48000.0;

static std::vector<float> sine(double hz, double seconds, double amplitude = 1.0)
{
	std::vector<float> out((size_t)(seconds * kRate));
	for (size_t i = 0; i < out.size(); ++i) {
		out[i] = (float)(amplitude * std::sin(2.0 * std::numbers::pi * hz * (double)i / kRate));
	}
	return out;
}

static uint32_t rng = 12345;
static double noise()
{
	rng ^= rng << 13;
	rng ^= rng >> 17;
	rng ^= rng << 5;
	return (double)rng / 2147483648.0 - 1.0;
}

// Runs `signal` through a modulator for `band`; returns the values after
// each frame.
static std::vector<double> run(const std::vector<float> &signal, const ModulatorConfig &config)
{
	SpectrumAnalyzer analyzer(kRate);
	AudioModulator modulator;
	modulator.configure(config);
	std::vector<double> values;
	const double dt = analyzer.frameSeconds();
	analyzer.process(signal.data(), signal.size(), [&](const SpectrumFrame &frame) {
		modulator.process(frame, dt);
		values.push_back(modulator.value());
	});
	return values;
}

static ModulatorConfig bandConfig(Band band)
{
	ModulatorConfig c;
	c.range = bandRange(band, 200.0, 2000.0);
	return c;
}

// The last frame of a signal.
static SpectrumFrame lastFrame(const std::vector<float> &signal, size_t blockSize = 0)
{
	SpectrumAnalyzer analyzer(kRate);
	SpectrumFrame last;
	auto sink = [&](const SpectrumFrame &f) { last = f; };
	if (blockSize == 0) {
		blockSize = signal.size();
	}
	for (size_t i = 0; i < signal.size(); i += blockSize) {
		analyzer.process(signal.data() + i, std::min(blockSize, signal.size() - i), sink);
	}
	return last;
}

static void testSpectrum()
{
	// A full-scale sine has power 0.5 (-3 dB), all in its own band.
	const SpectrumFrame f1k = lastFrame(sine(1000.0, 0.5));
	NEAR(f1k.bandPower(800.0, 1200.0), 0.5, 0.05);
	CHECK(f1k.bandPower(20.0, 400.0) < 0.001);
	CHECK(f1k.bandPower(4000.0, 20000.0) < 0.001);
	NEAR(f1k.bandLevel(800.0, 1200.0), 0.95, 0.02);

	// Each band hears its own tone.
	const SpectrumFrame f60 = lastFrame(sine(60.0, 0.5, 0.5));
	CHECK(f60.bandLevel(20.0, 200.0) > 0.8);
	CHECK(f60.bandLevel(200.0, 2000.0) < 0.2);
	CHECK(f60.bandLevel(2000.0, 20000.0) < 0.2);
	const SpectrumFrame f8k = lastFrame(sine(8000.0, 0.5, 0.5));
	CHECK(f8k.bandLevel(2000.0, 20000.0) > 0.8);
	CHECK(f8k.bandLevel(20.0, 200.0) < 0.2);

	// Silence is level 0.
	CHECK(lastFrame(std::vector<float>(24000, 0.0f)).bandLevel(20.0, 20000.0) == 0.0);

	// Block size makes no difference.
	const auto tone = sine(440.0, 0.4);
	NEAR(lastFrame(tone, 1).bandPower(300.0, 600.0), lastFrame(tone).bandPower(300.0, 600.0), 1e-6);
	NEAR(lastFrame(tone, 333).bandPower(300.0, 600.0), lastFrame(tone).bandPower(300.0, 600.0), 1e-6);

	// Frames come every 10 ms.
	SpectrumAnalyzer analyzer(kRate);
	int frames = 0;
	const auto second = sine(100.0, 1.0);
	analyzer.process(second.data(), second.size(), [&](const SpectrumFrame &) { ++frames; });
	CHECK(frames == 100);
	NEAR(analyzer.frameSeconds(), 0.01, 1e-9);

	// 44.1 kHz works too.
	SpectrumAnalyzer a441(44100.0);
	SpectrumFrame f;
	std::vector<float> s(22050);
	for (size_t i = 0; i < s.size(); ++i) {
		s[i] = (float)std::sin(2.0 * std::numbers::pi * 1000.0 * (double)i / 44100.0);
	}
	a441.process(s.data(), s.size(), [&](const SpectrumFrame &fr) { f = fr; });
	NEAR(f.bandPower(800.0, 1200.0), 0.5, 0.05);
}

static void testCrossovers()
{
	// A 300 Hz tone is a mid with the lows cut at 200 Hz, and a low with
	// it at 400 Hz.
	const SpectrumFrame f = lastFrame(sine(300.0, 0.5, 0.5));
	const BandRange lowsA = bandRange(Band::Lows, 200.0, 2000.0);
	const BandRange lowsB = bandRange(Band::Lows, 400.0, 2000.0);
	CHECK(f.bandLevel(lowsA.loHz, lowsA.hiHz) < 0.3);
	CHECK(f.bandLevel(lowsB.loHz, lowsB.hiHz) > 0.8);

	// The bands tile the range, and odd settings are kept in order.
	BandRange lows = bandRange(Band::Lows, 250.0, 3000.0), mids = bandRange(Band::Mids, 250.0, 3000.0),
		  highs = bandRange(Band::Highs, 250.0, 3000.0);
	CHECK(lows.hiHz == mids.loHz && mids.hiHz == highs.loHz);
	CHECK(lows.loHz == 20.0 && highs.hiHz == 20000.0);
	const BandRange crossed = bandRange(Band::Mids, 5000.0, 100.0);
	CHECK(crossed.loHz == 5000.0 && crossed.hiHz == 5000.0);
	const BandRange custom = bandRange(Band::Custom, 200.0, 2000.0, {500.0, 900.0});
	CHECK(custom.loHz == 500.0 && custom.hiHz == 900.0);
	const BandRange backwards = bandRange(Band::Custom, 200.0, 2000.0, {900.0, 500.0});
	CHECK(backwards.loHz == 500.0 && backwards.hiHz == 900.0);

	CHECK(bandFromKey("highs") == Band::Highs);
	CHECK(bandFromKey("nonsense", Band::Mids) == Band::Mids);
	CHECK(bandFromKey(nullptr) == Band::Lows);
	for (Band b : {Band::Lows, Band::Mids, Band::Highs, Band::Overall, Band::Custom}) {
		CHECK(bandFromKey(bandKey(b), Band::Overall == b ? Band::Lows : Band::Overall) == b);
	}

	// Moving a crossover moves power smoothly between bands.
	const SpectrumFrame g = lastFrame(sine(1000.0, 0.5));
	const double a = g.bandPower(20.0, 990.0), b = g.bandPower(20.0, 1010.0), c = g.bandPower(20.0, 1100.0);
	CHECK(a <= b && b <= c);
}

static void testEnvelope()
{
	EnvelopeFollower f;
	EnvelopeConfig c;
	c.attackMs = 10.0;
	c.releaseMs = 100.0;
	f.configure(c);
	// Rising to 1: 63% after one attack time constant.
	double v = 0.0;
	for (int i = 0; i < 10; ++i) {
		v = f.process(1.0, 0.001);
	}
	NEAR(v, 1.0 - std::exp(-1.0), 0.01);
	for (int i = 0; i < 2000; ++i) {
		f.process(1.0, 0.001);
	}
	CHECK(f.value() > 0.99);
	// Falling is slower than rising.
	for (int i = 0; i < 10; ++i) {
		v = f.process(0.0, 0.001);
	}
	CHECK(v > 0.9);
	for (int i = 0; i < 100; ++i) {
		v = f.process(0.0, 0.001);
	}
	NEAR(v, std::exp(-1.1) * 0.99, 0.05);

	// Zero times jump.
	c.attackMs = c.releaseMs = 0.0;
	f.configure(c);
	NEAR(f.process(0.7, 0.01), 0.7, 1e-9);
	NEAR(f.process(0.2, 0.01), 0.2, 1e-9);

	// Gate: under it is 0, over it rescales to 0..1.
	c.gate = 0.5;
	f.configure(c);
	NEAR(f.process(0.4, 0.01), 0.0, 1e-9);
	NEAR(f.process(0.75, 0.01), 0.5, 1e-9);
	NEAR(f.process(1.0, 0.01), 1.0, 1e-9);

	// Gain: 6 dB adds 0.1 to a level.
	c.gate = 0.0;
	c.gainDb = 6.0;
	f.configure(c);
	NEAR(f.process(0.5, 0.01), 0.6, 1e-9);
	c.gainDb = -60.0;
	f.configure(c);
	NEAR(f.process(0.9, 0.01), 0.0, 1e-9);
	c.gainDb = 60.0;
	f.configure(c);
	NEAR(f.process(0.0, 0.01), 1.0, 1e-9);
}

// A 60 Hz kick, 100 ms, decaying.
static void addKick(std::vector<float> &out, size_t at, double amplitude = 0.9)
{
	for (size_t i = 0; i < (size_t)(0.1 * kRate) && at + i < out.size(); ++i) {
		const double t = (double)i / kRate;
		out[at + i] += (float)(amplitude * std::exp(-t * 30.0) * std::sin(2.0 * std::numbers::pi * 60.0 * t));
	}
}

// A 20 ms burst of noise, high-passed by differencing.
static void addHat(std::vector<float> &out, size_t at, double amplitude = 0.5)
{
	double last = 0.0;
	for (size_t i = 0; i < (size_t)(0.03 * kRate) && at + i < out.size(); ++i) {
		const double n = noise();
		out[at + i] += (float)(amplitude * (n - last) * 0.5 * std::exp(-(double)i / (0.01 * kRate)));
		last = n;
	}
}

static double peak(const std::vector<double> &v, size_t from, size_t to)
{
	double p = 0.0;
	for (size_t i = from; i < std::min(to, v.size()); ++i) {
		p = std::max(p, v[i]);
	}
	return p;
}

static void testBandsApart()
{
	// Kicks on the beat, hats off the beat, 2 Hz each.
	std::vector<float> mix((size_t)(4.0 * kRate), 0.0f);
	for (int beat = 0; beat < 8; ++beat) {
		addKick(mix, (size_t)((beat * 0.5) * kRate));
		addHat(mix, (size_t)((beat * 0.5 + 0.25) * kRate));
	}
	ModulatorConfig lows = bandConfig(Band::Lows), highs = bandConfig(Band::Highs);
	lows.envelope.gate = highs.envelope.gate = 0.2;
	const auto lowValues = run(mix, lows);
	const auto highValues = run(mix, highs);
	CHECK(lowValues.size() > 300);

	// Frames: 100/s. Kicks at 0, 50, 100... Hats at 25, 75...
	for (int beat = 1; beat < 7; ++beat) {
		const size_t kick = (size_t)(beat * 50), hat = kick + 25;
		CHECK(peak(lowValues, kick, kick + 10) > 0.4);
		CHECK(peak(highValues, kick, kick + 10) < 0.15);
		CHECK(peak(highValues, hat, hat + 5) > 0.15);
		CHECK(peak(lowValues, hat + 3, hat + 6) < peak(lowValues, kick, kick + 10));
	}
	// Silence between: both fall away.
	CHECK(lowValues.back() < 0.9);
}

static void testOnsets()
{
	// Kicks over a steady pad: each kick is one onset.
	std::vector<float> mix = sine(70.0, 4.0, 0.05);
	for (int beat = 0; beat < 8; ++beat) {
		addKick(mix, (size_t)((0.5 + beat * 0.5) * kRate), 0.8);
	}
	ModulatorConfig c = bandConfig(Band::Lows);
	c.onset = true;
	c.onsetSensitivity = 0.6;
	c.envelope.releaseMs = 200.0;
	const auto values = run(mix, c);
	int onsets = 0;
	for (size_t i = 1; i < values.size(); ++i) {
		if (values[i] == 1.0 && values[i - 1] < 1.0) {
			++onsets;
		}
	}
	CHECK(onsets >= 7 && onsets <= 9);
	// A peak fades over the release time.
	size_t at = 45;
	while (at < values.size() && values[at] < 1.0) {
		++at;
	}
	CHECK(at < values.size());
	NEAR(values[at + 10], 0.5, 0.1);
	CHECK(values[at + 25] == 0.0);

	// A steady tone and silence fire nothing.
	const auto steady = run(sine(70.0, 2.0, 0.5), c);
	CHECK(std::count_if(steady.begin(), steady.end(), [](double v) { return v >= 1.0; }) == 0);
	const auto quiet = run(std::vector<float>(48000, 0.0f), c);
	CHECK(peak(quiet, 0, quiet.size()) == 0.0);
}

static void testShaper()
{
	Shaper s;
	ShapeConfig c;
	s.configure(c);
	NEAR(s.process(0.3, 0.01), 0.3, 1e-9);
	NEAR(s.process(0.8, 0.01), 0.8, 1e-9);

	// Amount scales and clips.
	c.amount = 0.5;
	s.configure(c);
	NEAR(s.process(0.8, 0.01), 0.4, 1e-9);
	c.amount = 2.0;
	s.configure(c);
	NEAR(s.process(0.8, 0.01), 1.0, 1e-9);
	c.amount = 0.0;
	s.configure(c);
	NEAR(s.process(0.8, 0.01), 0.0, 1e-9);

	// Curve: ease in keeps small values small; ease out lifts them.
	CHECK(Shaper::applyCurve(0.5, 1.0) < 0.1);
	CHECK(Shaper::applyCurve(0.5, -1.0) > 0.7);
	NEAR(Shaper::applyCurve(0.5, 0.0), 0.5, 1e-9);
	NEAR(Shaper::applyCurve(0.0, 0.7), 0.0, 1e-9);
	NEAR(Shaper::applyCurve(1.0, -0.7), 1.0, 1e-9);
	NEAR(Shaper::applyCurve(2.0, 0.3), 1.0, 1e-9);

	// Smoothing: the first value jumps, then it lags.
	Shaper smooth;
	ShapeConfig sc;
	sc.smoothingMs = 100.0;
	smooth.configure(sc);
	NEAR(smooth.process(0.0, 0.01), 0.0, 1e-9);
	double v = 0.0;
	for (int i = 0; i < 10; ++i) {
		v = smooth.process(1.0, 0.01);
	}
	NEAR(v, 1.0 - std::exp(-1.0), 0.01);
	smooth.reset();
	NEAR(smooth.process(1.0, 0.01), 1.0, 1e-9);
}

int main()
{
	testSpectrum();
	testCrossovers();
	testEnvelope();
	testBandsApart();
	testOnsets();
	testShaper();
	if (failures) {
		std::printf("%d check(s) failed\n", failures);
		return 1;
	}
	std::printf("audio-analysis-tests: all passed\n");
	return 0;
}
