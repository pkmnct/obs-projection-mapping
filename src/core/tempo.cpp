#include "core/tempo.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace pm::tempo {

namespace {

double posmod(double x, double m)
{
	const double r = std::fmod(x, m);
	return r < 0.0 ? r + m : r;
}

double secondsBetween(uint64_t from, uint64_t to)
{
	return to >= from ? (double)(to - from) * 1e-9 : -(double)(from - to) * 1e-9;
}

uint64_t hash64(uint64_t x)
{
	// splitmix64
	x += 0x9E3779B97F4A7C15ull;
	x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
	x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
	return x ^ (x >> 31);
}

double randomLevel(uint32_t seed, int64_t cycle)
{
	const uint64_t h = hash64(((uint64_t)seed << 32) ^ (uint64_t)cycle);
	return (double)(h >> 11) * (1.0 / 9007199254740992.0); // 53 bits -> [0, 1)
}

struct SourceInfo {
	Source source;
	const char *key;
	const char *label;
};

constexpr std::array<SourceInfo, kSourceCount> kSources = {{
	{Source::Internal, "internal", "Internal"},
	{Source::MidiClock, "midi_clock", "MIDI clock"},
	{Source::AbletonLink, "ableton_link", "Ableton Link"},
	{Source::ProDjLink, "pro_dj_link", "Pro DJ Link"},
	{Source::Audio, "audio", "Audio"},
}};

// Auto mode follows the first live input in this order.
constexpr std::array<Source, 4> kPriority = {Source::ProDjLink, Source::AbletonLink, Source::MidiClock, Source::Audio};

struct ShapeInfo {
	Shape shape;
	const char *key;
	const char *label;
};

constexpr std::array<ShapeInfo, kShapeCount> kShapes = {{
	{Shape::Sine, "sine", "Sine"},
	{Shape::Triangle, "triangle", "Triangle"},
	{Shape::SawUp, "saw_up", "Saw up"},
	{Shape::SawDown, "saw_down", "Saw down"},
	{Shape::Square, "square", "Square"},
	{Shape::Pulse, "pulse", "Pulse"},
	{Shape::Random, "random", "Random"},
	{Shape::SmoothRandom, "smooth_random", "Smooth random"},
}};

} // namespace

double clampBpm(double bpm)
{
	if (!std::isfinite(bpm)) {
		return kDefaultBpm;
	}
	return std::clamp(bpm, kMinBpm, kMaxBpm);
}

// --- Timeline ----------------------------------------------------------------

double Timeline::beatAt(uint64_t ns) const
{
	return anchorBeat_ + secondsBetween(anchorNs_, ns) * bpm_ / 60.0;
}

uint64_t Timeline::timeOfBeat(double beat) const
{
	const double offsetNs = (beat - anchorBeat_) * 60.0 / bpm_ * 1e9;
	const double ns = (double)anchorNs_ + offsetNs;
	return ns <= 0.0 ? 0 : (uint64_t)std::llround(ns);
}

void Timeline::setBpm(double bpm, uint64_t ns)
{
	anchorBeat_ = beatAt(ns);
	anchorNs_ = ns;
	bpm_ = clampBpm(bpm);
}

void Timeline::setQuantum(int quantum)
{
	quantum_ = std::clamp(quantum, 1, kMaxQuantum);
}

void Timeline::setBeat(double beat, uint64_t ns)
{
	anchorBeat_ = beat;
	anchorNs_ = ns;
}

void Timeline::shift(double beats)
{
	anchorBeat_ += beats;
}

double Timeline::alignBeat(uint64_t ns, std::optional<int> beatInBar, double gain, double snapBeats)
{
	const double beat = beatAt(ns);
	double target;
	if (beatInBar) {
		const int q = quantum_;
		const int position = ((*beatInBar % q) + q) % q;
		target = std::round((beat - position) / q) * q + position;
	} else {
		target = std::round(beat);
	}
	const double error = target - beat;
	if (std::abs(error) > snapBeats) {
		setBeat(target, ns);
	} else {
		shift(error * std::clamp(gain, 0.0, 1.0));
	}
	return error;
}

// --- Tap tempo ---------------------------------------------------------------

std::optional<double> TapTempo::tap(uint64_t ns)
{
	const double interval = secondsBetween(last_, ns);
	if (count_ == 0 || interval <= 0.0 || interval > kResetSeconds) {
		reset();
		count_ = 1;
		last_ = ns;
		return std::nullopt;
	}

	if (stored_ > 0) {
		double sum = 0.0;
		for (int i = 0; i < stored_; ++i) {
			sum += intervals_[i];
		}
		const double average = sum / stored_;
		if (interval < average * 0.6 || interval > average * 1.6) {
			// A different tempo: the previous tap starts the new series.
			stored_ = 0;
			next_ = 0;
			count_ = 1;
		}
	}

	intervals_[next_] = interval;
	next_ = (next_ + 1) % kMaxIntervals;
	stored_ = std::min(stored_ + 1, kMaxIntervals);
	++count_;
	last_ = ns;

	double sum = 0.0;
	for (int i = 0; i < stored_; ++i) {
		sum += intervals_[i];
	}
	return clampBpm(60.0 / (sum / stored_));
}

void TapTempo::reset()
{
	last_ = 0;
	count_ = 0;
	stored_ = 0;
	next_ = 0;
}

// --- Engine ------------------------------------------------------------------

const char *sourceKey(Source source)
{
	return kSources[(size_t)source].key;
}

const char *sourceLabel(Source source)
{
	return kSources[(size_t)source].label;
}

std::optional<Source> sourceFromKey(std::string_view key)
{
	for (const SourceInfo &info : kSources) {
		if (key == info.key) {
			return info.source;
		}
	}
	return std::nullopt;
}

int Snapshot::beatInBar() const
{
	return (int)posmod(std::floor(beat), quantum);
}

double Snapshot::beatPhase() const
{
	return beat - std::floor(beat);
}

double Snapshot::barPhase() const
{
	return posmod(beat, quantum) / quantum;
}

int64_t Snapshot::bar() const
{
	return (int64_t)std::floor(beat / quantum);
}

void Engine::setMode(std::optional<Source> mode)
{
	mode_ = mode;
}

bool Engine::live(Source source, uint64_t ns) const
{
	if (source == Source::Internal) {
		return true;
	}
	const SourceStatus &s = status_[(size_t)source];
	if (!s.seen) {
		return false;
	}
	// Observations stamped on other threads may be a little after `ns`.
	return secondsBetween(s.lastNs, ns) <= kTimeoutSeconds;
}

Source Engine::active(uint64_t ns) const
{
	if (mode_) {
		return live(*mode_, ns) ? *mode_ : Source::Internal;
	}
	for (Source source : kPriority) {
		if (live(source, ns)) {
			return source;
		}
	}
	return Source::Internal;
}

const SourceStatus &Engine::status(Source source) const
{
	return status_[(size_t)source];
}

void Engine::observe(Source source, const Observation &o)
{
	if (source == Source::Internal) {
		return;
	}
	SourceStatus &s = status_[(size_t)source];
	s.seen = true;
	s.lastNs = std::max(s.lastNs, o.ns);
	if (o.bpm) {
		s.bpm = clampBpm(*o.bpm);
	}
	s.playing = o.playing;

	if (active(o.ns) != source) {
		return;
	}
	if (o.bpm) {
		timeline_.setBpm(*o.bpm, o.ns);
	}
	if (o.timelineBeat) {
		timeline_.setBeat(*o.timelineBeat, o.ns);
	} else if (o.beat) {
		timeline_.alignBeat(o.ns, o.beatInBar, kPhaseGain, kSnapBeats);
	}
	// If the input stops, the internal tempo carries on where it left off.
	internalBpm_ = timeline_.bpm();
}

void Engine::tap(uint64_t ns)
{
	const std::optional<double> bpm = tap_.tap(ns);
	if (active(ns) != Source::Internal) {
		// External tempo: the first tap only says where beat 1 is.
		if (tap_.count() == 1) {
			timeline_.alignBeat(ns, 0, 1.0, 0.0);
		}
		return;
	}
	if (bpm) {
		internalBpm_ = *bpm;
		timeline_.setBpm(*bpm, ns);
	}
	// Each tap is a beat, the first of the series beat 1 of a bar.
	timeline_.alignBeat(ns, (tap_.count() - 1) % timeline_.quantum(), 1.0, 0.0);
}

void Engine::setInternalBpm(double bpm, uint64_t ns)
{
	internalBpm_ = clampBpm(bpm);
	if (active(ns) == Source::Internal) {
		timeline_.setBpm(internalBpm_, ns);
	}
}

void Engine::resync(uint64_t ns)
{
	timeline_.alignBeat(ns, 0, 1.0, 0.0);
}

Snapshot Engine::snapshot(uint64_t ns) const
{
	Snapshot snap;
	snap.source = active(ns);
	snap.bpm = timeline_.bpm();
	snap.beat = timeline_.beatAt(ns);
	snap.quantum = timeline_.quantum();
	snap.playing = snap.source == Source::Internal || status_[(size_t)snap.source].playing;
	return snap;
}

// --- Quantizing ----------------------------------------------------------------

double nextBoundary(double beat, double interval)
{
	if (interval <= 0.0) {
		return beat;
	}
	return std::ceil(beat / interval - 1e-6) * interval;
}

bool crossed(double from, double to, double interval)
{
	if (interval <= 0.0 || !(to > from)) {
		return false;
	}
	return std::floor(to / interval) > std::floor(from / interval);
}

const std::array<Division, 11> kDivisions = {{
	{1.0 / 16.0, "1/16 beat"},
	{1.0 / 8.0, "1/8 beat"},
	{1.0 / 4.0, "1/4 beat"},
	{1.0 / 2.0, "1/2 beat"},
	{1.0, "1 beat"},
	{2.0, "2 beats"},
	{4.0, "4 beats"},
	{8.0, "8 beats"},
	{16.0, "16 beats"},
	{32.0, "32 beats"},
	{64.0, "64 beats"},
}};

// --- Modulators ----------------------------------------------------------------

const char *shapeKey(Shape shape)
{
	return kShapes[(size_t)shape].key;
}

const char *shapeLabel(Shape shape)
{
	return kShapes[(size_t)shape].label;
}

std::optional<Shape> shapeFromKey(std::string_view key)
{
	for (const ShapeInfo &info : kShapes) {
		if (key == info.key) {
			return info.shape;
		}
	}
	return std::nullopt;
}

double lfoValue(const Lfo &lfo, double beat)
{
	const double period = lfo.periodBeats > 0.0 ? lfo.periodBeats : 1.0;
	const double x = beat / period + lfo.phase;
	const double cycleStart = std::floor(x);
	const double f = x - cycleStart;
	const auto cycle = (int64_t)cycleStart;
	const double width = std::clamp(lfo.width, 0.001, 1.0);

	switch (lfo.shape) {
	case Shape::Sine:
		return 0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * f);
	case Shape::Triangle:
		return f < 0.5 ? 2.0 * f : 2.0 - 2.0 * f;
	case Shape::SawUp:
		return f;
	case Shape::SawDown:
		return 1.0 - f;
	case Shape::Square:
		return f < width ? 1.0 : 0.0;
	case Shape::Pulse: {
		if (f >= width) {
			return 0.0;
		}
		const double d = 1.0 - f / width;
		return d * d;
	}
	case Shape::Random:
		return randomLevel(lfo.seed, cycle);
	case Shape::SmoothRandom: {
		const double a = randomLevel(lfo.seed, cycle);
		const double b = randomLevel(lfo.seed, cycle + 1);
		const double s = f * f * (3.0 - 2.0 * f);
		return a + (b - a) * s;
	}
	}
	return 0.0;
}

// --- Clips -------------------------------------------------------------------

namespace {

// The loop as [start, end) in media seconds; empty if it has no length.
bool loopRange(const LoopSpec &spec, double &start, double &end)
{
	start = std::max(0.0, spec.loopStart);
	end = spec.loopEnd > start ? spec.loopEnd : spec.duration;
	if (spec.duration > 0.0) {
		start = std::min(start, spec.duration);
		end = std::min(end, spec.duration);
	}
	return end > start;
}

} // namespace

double loopBeats(const LoopSpec &spec)
{
	if (spec.loopBeats > 0.0) {
		return spec.loopBeats;
	}
	double start, end;
	if (spec.clipBpm <= 0.0 || !loopRange(spec, start, end)) {
		return 0.0;
	}
	return std::max(1.0, std::round((end - start) * spec.clipBpm / 60.0));
}

std::optional<double> lockedPosition(const LoopSpec &spec, double beat, double launchBeat)
{
	double start, end;
	const double beats = loopBeats(spec);
	if (beats <= 0.0 || !loopRange(spec, start, end)) {
		return std::nullopt;
	}
	const double length = end - start;
	const double downbeat = posmod(spec.downbeat - start, length) / length;
	const double progress = posmod((beat - launchBeat) / beats, 1.0);
	return start + posmod(downbeat + progress, 1.0) * length;
}

double speedRatio(double bpm, double clipBpm, double multiplier)
{
	const double ratio = clipBpm > 0.0 ? bpm / clipBpm * multiplier : multiplier;
	if (!std::isfinite(ratio)) {
		return 1.0;
	}
	return std::clamp(ratio, 0.1, 8.0);
}

} // namespace pm::tempo
