// Standalone tests for the beat detector (no OBS, no framework): synthetic
// click tracks and drum patterns, with noise and tempo changes.

#include "core/beat-detect.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <numbers>
#include <vector>

using namespace pm::tempo;

static int failures = 0;

static void check(bool ok, const char *expr, int line)
{
	if (!ok) {
		std::printf("beat-detect-tests.cpp:%d: CHECK failed: %s\n", line, expr);
		++failures;
	}
}

#define CHECK(cond) check((cond), #cond, __LINE__)

constexpr uint64_t kSecond = 1'000'000'000ull;
// A start time well away from zero, like os_gettime_ns.
constexpr uint64_t T0 = 1000 * kSecond;

// --- Signals -------------------------------------------------------------------

class Random {
public:
	explicit Random(uint32_t seed) : state_(seed * 2654435761u + 1u) {}
	uint32_t next()
	{
		state_ ^= state_ << 13;
		state_ ^= state_ >> 17;
		state_ ^= state_ << 5;
		return state_;
	}
	// Uniform in [-1, 1).
	double noise() { return (double)next() / 2147483648.0 - 1.0; }
	int between(int lo, int hi) { return lo + (int)(next() % (uint32_t)(hi - lo + 1)); }

private:
	uint32_t state_;
};

enum class Hit {
	Click, // a 6 ms noise burst
	Kick,  // a falling sine thump, 100 ms
	Snare, // noise and a tone, 120 ms
	Hat,   // a quiet bright noise burst, 30 ms
};

struct Event {
	double seconds;
	Hit hit;
};

static void add(std::vector<float> &out, double sr, const Event &e, Random &rng)
{
	const auto start = (size_t)std::llround(e.seconds * sr);
	double lastNoise = 0.0;
	for (size_t i = 0; start + i < out.size(); ++i) {
		const double t = (double)i / sr;
		double v = 0.0;
		switch (e.hit) {
		case Hit::Click:
			if (t > 0.006) {
				return;
			}
			v = 0.6 * rng.noise() * std::exp(-t / 0.002);
			break;
		case Hit::Kick: {
			if (t > 0.1) {
				return;
			}
			// 150 Hz falling to 50 Hz.
			const double phase = 2.0 * std::numbers::pi * (50.0 * t + 100.0 * 0.02 * (1.0 - std::exp(-t / 0.02)));
			v = 0.8 * std::sin(phase) * std::exp(-t / 0.04);
			break;
		}
		case Hit::Snare:
			if (t > 0.12) {
				return;
			}
			v = (0.3 * rng.noise() + 0.2 * std::sin(2.0 * std::numbers::pi * 190.0 * t)) * std::exp(-t / 0.035);
			break;
		case Hit::Hat: {
			if (t > 0.03) {
				return;
			}
			// Differenced noise: mostly highs.
			const double n = rng.noise();
			v = 0.12 * (n - lastNoise) * std::exp(-t / 0.008);
			lastNoise = n;
			break;
		}
		}
		out[start + i] += (float)v;
	}
}

// Beat times (seconds) from `from` to `to` at `bpm`, the first at `from`.
static std::vector<double> beatsAt(double bpm, double from, double to)
{
	std::vector<double> beats;
	for (double t = from; t < to; t += 60.0 / bpm) {
		beats.push_back(t);
	}
	return beats;
}

static std::vector<float> render(double seconds, double sr, const std::vector<Event> &events, double noiseRms,
				 uint32_t seed)
{
	Random rng(seed);
	std::vector<float> out((size_t)(seconds * sr));
	const double amp = noiseRms * std::sqrt(3.0); // uniform noise of that RMS
	for (float &s : out) {
		s = (float)(amp * rng.noise());
	}
	for (const Event &e : events) {
		add(out, sr, e, rng);
	}
	return out;
}

static std::vector<Event> clicks(const std::vector<double> &beats)
{
	std::vector<Event> events;
	for (double t : beats) {
		events.push_back({t, Hit::Click});
	}
	return events;
}

// Kick on every beat, snare on 2 and 4, hats on the eighths.
static std::vector<Event> drums(const std::vector<double> &beats)
{
	std::vector<Event> events;
	for (size_t i = 0; i < beats.size(); ++i) {
		events.push_back({beats[i], Hit::Kick});
		if (i % 2 == 1) {
			events.push_back({beats[i], Hit::Snare});
		}
		events.push_back({beats[i], Hit::Hat});
		const double next = i + 1 < beats.size() ? beats[i + 1] : beats[i] + (beats[i] - beats[i - 1]);
		events.push_back({(beats[i] + next) / 2.0, Hit::Hat});
	}
	return events;
}

// --- Running the detector ---------------------------------------------------------

struct Run {
	std::vector<BeatEvent> beats;
	std::vector<double> bpmEachSecond; // detector.bpm() at the end of each second
	std::vector<double> confidenceEachSecond;
	BandLevels levels;
};

// Feeds the signal in blocks of random size, as an audio callback would;
// `jitterMs` shakes the block timestamps.
static Run feed(const std::vector<float> &signal, double sr, uint32_t seed, double jitterMs = 0.0)
{
	BeatDetector detector(sr);
	Random rng(seed);
	Run run;
	size_t pos = 0;
	size_t nextSecond = (size_t)sr;
	while (pos < signal.size()) {
		const size_t n = std::min(signal.size() - pos, (size_t)rng.between(64, 1100));
		const double jitter = jitterMs * 1e6 * rng.noise();
		const auto ns = (uint64_t)((double)T0 + (double)pos * 1e9 / sr + jitter);
		detector.process(signal.data() + pos, n, ns, run.beats);
		pos += n;
		if (pos >= nextSecond) {
			run.bpmEachSecond.push_back(detector.bpm());
			run.confidenceEachSecond.push_back(detector.confidence());
			nextSecond += (size_t)sr;
		}
	}
	run.levels = detector.levels();
	return run;
}

static double seconds(uint64_t ns)
{
	return (double)(ns - T0) * 1e-9;
}

struct Accuracy {
	int expected = 0; // true beats in the window
	int reported = 0; // beats reported in the window
	int matched = 0;  // reported beats within 20 ms of a true one
	double meanErrorMs = 0.0;
	double maxErrorMs = 0.0;
	double worstBpmError = 0.0;
	double minConfidence = 1.0;
};

// Compares reported beats with the truth from `from` to `to` (seconds), and
// the tempo each second against `bpmAt`.
template <typename BpmAt>
static Accuracy measure(const Run &run, const std::vector<double> &truth, double from, double to, BpmAt bpmAt)
{
	Accuracy a;
	for (double t : truth) {
		a.expected += t >= from && t < to;
	}
	double sum = 0.0;
	for (const BeatEvent &b : run.beats) {
		const double t = seconds(b.ns);
		if (t < from || t >= to) {
			continue;
		}
		++a.reported;
		double nearest = 1e9;
		for (double x : truth) {
			nearest = std::min(nearest, std::abs(x - t));
		}
		const double ms = nearest * 1000.0;
		if (ms <= 20.0) {
			++a.matched;
		}
		sum += ms;
		a.maxErrorMs = std::max(a.maxErrorMs, ms);
		a.minConfidence = std::min(a.minConfidence, b.confidence);
	}
	a.meanErrorMs = a.reported ? sum / a.reported : 0.0;
	for (size_t s = 0; s < run.bpmEachSecond.size(); ++s) {
		const double t = (double)(s + 1);
		if (t >= from && t < to) {
			a.worstBpmError = std::max(a.worstBpmError, std::abs(run.bpmEachSecond[s] - bpmAt(t)));
		}
	}
	return a;
}

static void report(const char *name, const Accuracy &a)
{
	std::printf("  %-28s beats %3d/%3d, %3d within 20 ms, error mean %5.1f ms max %5.1f ms, "
		    "bpm error <= %.2f, confidence >= %.2f\n",
		    name, a.reported, a.expected, a.matched, a.meanErrorMs, a.maxErrorMs, a.worstBpmError,
		    a.minConfidence);
}

// After settling: the tempo within 1 BPM, every beat reported (one may
// straddle the window's edges) and within 20 ms, and sure of it.
static void expectLocked(const Accuracy &a, double minConfidence = 0.6)
{
	CHECK(a.worstBpmError <= 1.0);
	CHECK(a.reported >= a.expected - 1 && a.reported <= a.expected + 1);
	CHECK(a.matched == a.reported);
	CHECK(a.maxErrorMs <= 20.0);
	CHECK(a.minConfidence >= minConfidence);
}

// --- Tests ---------------------------------------------------------------------

constexpr double kSettle = 8.0; // seconds before the tracker must be locked

static void testClickTracks()
{
	std::printf("click tracks, 48 kHz, light noise:\n");
	const double tempos[] = {70.0, 85.0, 100.0, 120.0, 128.0, 140.0, 160.0, 174.0};
	uint32_t seed = 1;
	for (double bpm : tempos) {
		const double sr = 48000.0, length = 24.0;
		const std::vector<double> truth = beatsAt(bpm, 0.37, length);
		const Run run = feed(render(length, sr, clicks(truth), 0.01, seed), sr, seed);
		++seed;
		char name[64];
		std::snprintf(name, sizeof name, "%.0f BPM", bpm);
		const Accuracy a = measure(run, truth, kSettle, length - 1.0, [&](double) { return bpm; });
		report(name, a);
		expectLocked(a);
	}
}

static void testNoiseAndRates()
{
	std::printf("clicks in noise, other sample rates, timestamp jitter:\n");
	struct Case {
		const char *name;
		double bpm, sr, noise, jitterMs, minConfidence;
	};
	// The 6 ms clicks barely stand out of -20 dB noise: tracked, but with
	// less confidence.
	const Case cases[] = {
		{"124 BPM, noise -26 dB", 124.0, 48000.0, 0.05, 0.0, 0.6},
		{"96 BPM, noise -20 dB", 96.0, 48000.0, 0.1, 0.0, 0.1},
		{"132 BPM, 44.1 kHz", 132.0, 44100.0, 0.02, 0.0, 0.6},
		{"110 BPM, jitter 5 ms", 110.0, 48000.0, 0.02, 5.0, 0.6},
	};
	uint32_t seed = 100;
	for (const Case &c : cases) {
		const double length = 24.0;
		const std::vector<double> truth = beatsAt(c.bpm, 0.11, length);
		const Run run = feed(render(length, c.sr, clicks(truth), c.noise, seed), c.sr, seed, c.jitterMs);
		++seed;
		const Accuracy a = measure(run, truth, kSettle, length - 1.0, [&](double) { return c.bpm; });
		report(c.name, a);
		expectLocked(a, c.minConfidence);
	}
}

static void testDrums()
{
	std::printf("drum patterns (kick, snare on 2 and 4, eighth hats):\n");
	const double tempos[] = {90.0, 124.0, 150.0};
	uint32_t seed = 200;
	for (double bpm : tempos) {
		const double sr = 48000.0, length = 24.0;
		const std::vector<double> truth = beatsAt(bpm, 0.25, length);
		const Run run = feed(render(length, sr, drums(truth), 0.01, seed), sr, seed);
		++seed;
		char name[64];
		std::snprintf(name, sizeof name, "%.0f BPM drums", bpm);
		const Accuracy a = measure(run, truth, kSettle, length - 1.0, [&](double) { return bpm; });
		report(name, a);
		expectLocked(a);
	}
}

static void testTempoChange()
{
	std::printf("tempo changes:\n");
	struct Case {
		const char *name;
		double from, to;
	};
	const Case cases[] = {
		{"120 -> 126 BPM at 16 s", 120.0, 126.0},
		{"128 -> 100 BPM at 16 s", 128.0, 100.0},
	};
	uint32_t seed = 300;
	for (const Case &c : cases) {
		const double sr = 48000.0, change = 16.0, length = 36.0;
		std::vector<double> truth = beatsAt(c.from, 0.2, change);
		const std::vector<double> after = beatsAt(c.to, truth.back() + 60.0 / c.from, length);
		truth.insert(truth.end(), after.begin(), after.end());
		const Run run = feed(render(length, sr, clicks(truth), 0.02, seed), sr, seed);
		++seed;
		auto bpmAt = [&](double t) { return t < change ? c.from : c.to; };
		const Accuracy before = measure(run, truth, kSettle, change, bpmAt);
		const Accuracy settled = measure(run, truth, change + 10.0, length - 1.0, bpmAt);
		char name[96];
		std::snprintf(name, sizeof name, "%s, before", c.name);
		report(name, before);
		std::snprintf(name, sizeof name, "%s, after 10 s", c.name);
		report(name, settled);
		expectLocked(before);
		expectLocked(settled);
	}
}

static void testRestart()
{
	std::printf("audio stops and restarts:\n");
	// 12 s at 120 BPM, nothing for 5 s, then 16 s at 100 BPM.
	const double sr = 48000.0, gap = 5.0;
	const std::vector<double> first = beatsAt(120.0, 0.3, 12.0);
	const std::vector<double> second = beatsAt(100.0, 0.05, 16.0);
	const std::vector<float> a = render(12.0, sr, clicks(first), 0.01, 600);
	const std::vector<float> b = render(16.0, sr, clicks(second), 0.01, 601);

	BeatDetector detector(sr);
	Run run;
	const size_t block = 480;
	for (size_t pos = 0; pos < a.size(); pos += block) {
		detector.process(a.data() + pos, std::min(block, a.size() - pos), T0 + (uint64_t)(pos * 1e9 / sr), run.beats);
	}
	const uint64_t restart = T0 + (uint64_t)((12.0 + gap) * 1e9);
	for (size_t pos = 0; pos < b.size(); pos += block) {
		detector.process(b.data() + pos, std::min(block, b.size() - pos), restart + (uint64_t)(pos * 1e9 / sr),
				 run.beats);
		if ((pos + block) % (size_t)sr < block) {
			run.bpmEachSecond.push_back(detector.bpm());
		}
	}
	// Times after the restart, in seconds from it.
	std::vector<double> truth;
	for (double t : second) {
		truth.push_back(t + 12.0 + gap);
	}
	const double from = 12.0 + gap + kSettle, to = 12.0 + gap + 15.0;
	Accuracy acc = measure(run, truth, from, to, [](double) { return 100.0; });
	// measure() reads the tempo per second from the start; here it starts
	// at the restart.
	acc.worstBpmError = 0.0;
	for (size_t s = (size_t)kSettle; s < run.bpmEachSecond.size(); ++s) {
		acc.worstBpmError = std::max(acc.worstBpmError, std::abs(run.bpmEachSecond[s] - 100.0));
	}
	report("120, gap 5 s, 100 BPM", acc);
	expectLocked(acc);
	// Nothing reported during the gap, nor beats of the old tempo after it.
	for (const BeatEvent &e : run.beats) {
		const double t = seconds(e.ns);
		CHECK(t < 12.0 || t >= 12.0 + gap);
	}
}

static void testNoBeat()
{
	std::printf("no beat:\n");
	const double sr = 48000.0, length = 16.0;

	// Silence: nothing at all.
	const Run silent = feed(std::vector<float>((size_t)(length * sr), 0.0f), sr, 400);
	std::printf("  silence: %zu beats, confidence %.2f\n", silent.beats.size(),
		    silent.confidenceEachSecond.back());
	CHECK(silent.beats.empty());
	CHECK(silent.confidenceEachSecond.back() == 0.0);
	CHECK(silent.levels.overall == 0.0);

	// A noisy room: beats may be guessed, but never with confidence.
	const Run room = feed(render(length, sr, {}, 0.05, 401), sr, 401);
	double maxConfidence = 0.0;
	for (const BeatEvent &b : room.beats) {
		maxConfidence = std::max(maxConfidence, b.confidence);
	}
	std::printf("  white noise -26 dB: %zu beats, confidence <= %.2f\n", room.beats.size(), maxConfidence);
	CHECK(maxConfidence < 0.25);
}

static void testLevels()
{
	std::printf("band levels:\n");
	const double sr = 48000.0;
	auto tone = [&](double hz, double amp) {
		std::vector<float> out((size_t)sr);
		for (size_t i = 0; i < out.size(); ++i) {
			out[i] = (float)(amp * std::sin(2.0 * std::numbers::pi * hz * (double)i / sr));
		}
		return out;
	};
	const BandLevels bass = feed(tone(60.0, 0.5), sr, 500).levels;
	const BandLevels voice = feed(tone(700.0, 0.5), sr, 501).levels;
	const BandLevels hiss = feed(tone(8000.0, 0.5), sr, 502).levels;
	const BandLevels quiet = feed(tone(700.0, 0.005), sr, 503).levels;
	std::printf("  60 Hz:   low %.2f mid %.2f high %.2f overall %.2f\n", bass.low, bass.mid, bass.high, bass.overall);
	std::printf("  700 Hz:  low %.2f mid %.2f high %.2f overall %.2f\n", voice.low, voice.mid, voice.high,
		    voice.overall);
	std::printf("  8 kHz:   low %.2f mid %.2f high %.2f overall %.2f\n", hiss.low, hiss.mid, hiss.high, hiss.overall);
	std::printf("  -49 dB:  overall %.2f\n", quiet.overall);
	// A sine at half scale is -9 dB RMS: 0.85 of the -60..0 dB range.
	CHECK(std::abs(bass.low - 0.85) < 0.05 && bass.high < 0.2);
	CHECK(std::abs(voice.mid - 0.85) < 0.05 && voice.low < 0.5 && voice.high < 0.5);
	CHECK(std::abs(hiss.high - 0.85) < 0.05 && hiss.low < 0.2);
	CHECK(std::abs(voice.overall - 0.85) < 0.05);
	CHECK(std::abs(quiet.overall - 0.18) < 0.05);
}

int main()
{
	testClickTracks();
	testNoiseAndRates();
	testDrums();
	testTempoChange();
	testRestart();
	testNoBeat();
	testLevels();
	if (failures) {
		std::printf("%d failure(s)\n", failures);
		return 1;
	}
	std::printf("beat-detect-tests: all passed\n");
	return 0;
}
