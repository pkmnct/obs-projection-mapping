#pragma once

// Tempo: one shared beat clock for the whole plugin. Clips, modulators and
// quantized actions read it; inputs (tap, MIDI clock, Ableton Link, Pioneer
// Pro DJ Link, audio) drive it.
//
//   Timeline   beat = anchorBeat + (t - anchorTime) * bpm / 60
//              Bars start on multiples of the quantum (beats per bar).
//   Engine     picks the input that drives the timeline, follows its tempo
//              and pulls the phase onto its beats; falls back to the
//              internal tempo (last tempo heard, or tapped) when it stops.
//
// Times are monotonic nanoseconds (os_gettime_ns in the plugin). No OBS or
// Qt dependency.

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace pm::tempo {

constexpr double kMinBpm = 20.0;
constexpr double kMaxBpm = 999.0;
constexpr double kDefaultBpm = 120.0;
constexpr int kDefaultQuantum = 4;
constexpr int kMaxQuantum = 32;

double clampBpm(double bpm);

// --- Timeline ----------------------------------------------------------------

class Timeline {
public:
	double bpm() const { return bpm_; }
	int quantum() const { return quantum_; }

	double beatAt(uint64_t ns) const;
	// The time a beat falls on; beats before the anchor give earlier times
	// (clamped at 0).
	uint64_t timeOfBeat(double beat) const;

	// Changes tempo without moving the beat at `ns`.
	void setBpm(double bpm, uint64_t ns);
	void setQuantum(int quantum);
	// Jumps: `beat` is now at `ns`.
	void setBeat(double beat, uint64_t ns);
	// Moves the phase by `beats` (positive = ahead).
	void shift(double beats);

	// A beat was heard at `ns`. Pulls the timeline onto it: the nearest
	// whole beat, or with `beatInBar` (0-based) the nearest beat with that
	// position in the bar. Errors over `snapBeats` jump; smaller ones move
	// by `gain` of the error, so jitter averages out. Returns the error in
	// beats before correction (target - timeline).
	double alignBeat(uint64_t ns, std::optional<int> beatInBar, double gain, double snapBeats);

private:
	double bpm_ = kDefaultBpm;
	int quantum_ = kDefaultQuantum;
	uint64_t anchorNs_ = 0;
	double anchorBeat_ = 0.0;
};

// --- Tap tempo ---------------------------------------------------------------

class TapTempo {
public:
	static constexpr double kResetSeconds = 2.0;
	static constexpr int kMaxIntervals = 8;

	// Returns the tempo once there are two taps in a series. A pause over
	// kResetSeconds starts a new series; so does an interval far off the
	// series' average (a new tempo is being tapped).
	std::optional<double> tap(uint64_t ns);
	// Taps in the current series so far, counting this one (1 = first).
	int count() const { return count_; }
	void reset();

private:
	uint64_t last_ = 0;
	int count_ = 0;
	std::array<double, kMaxIntervals> intervals_{};
	int stored_ = 0; // intervals stored, up to kMaxIntervals
	int next_ = 0;   // ring position
};

// --- Engine ------------------------------------------------------------------

enum class Source {
	Internal,    // the internal tempo: last tempo heard, set or tapped
	MidiClock,   // 24 ppqn MIDI clock from a mixer, CDJ or DAW
	AbletonLink, // a Link session (Traktor, Rekordbox, Serato, Ableton)
	ProDjLink,   // Pioneer CDJ/XDJ beat packets
	Audio,       // beats detected in an OBS audio source
};
constexpr int kSourceCount = 5;

const char *sourceKey(Source source);   // stable, for saved files
const char *sourceLabel(Source source); // shown in the UI
std::optional<Source> sourceFromKey(std::string_view key);

// What an input reports. Fill in what it knows.
struct Observation {
	uint64_t ns = 0;
	std::optional<double> bpm;         // the tempo now (effective, pitch included)
	bool beat = false;                 // a beat happened at `ns`
	std::optional<int> beatInBar;      // with `beat`: its position in the bar, 0-based
	std::optional<double> timelineBeat; // the exact beat at `ns` (Link); wins over `beat`
	bool playing = true;               // false: transport stopped, deck paused
};

struct SourceStatus {
	bool seen = false;
	uint64_t lastNs = 0;
	double bpm = 0.0;
	bool playing = false;
};

struct Snapshot {
	double bpm = kDefaultBpm;
	double beat = 0.0;
	int quantum = kDefaultQuantum;
	Source source = Source::Internal;
	bool playing = true;

	// Position in the bar, 0-based, and the fraction of the current beat.
	int beatInBar() const;
	double beatPhase() const;
	// Fraction of the bar, 0..1.
	double barPhase() const;
	int64_t bar() const;
};

class Engine {
public:
	// An input that has sent nothing for this long is gone.
	static constexpr double kTimeoutSeconds = 2.0;
	// Phase correction for inputs that report beats.
	static constexpr double kPhaseGain = 0.5;
	static constexpr double kSnapBeats = 0.2;

	// The input to follow; nullopt follows the highest-priority live one
	// (Pro DJ Link, Link, MIDI clock, audio, then internal).
	void setMode(std::optional<Source> mode);
	std::optional<Source> mode() const { return mode_; }

	// The input driving the timeline at `ns`.
	Source active(uint64_t ns) const;
	bool live(Source source, uint64_t ns) const;
	const SourceStatus &status(Source source) const;

	void observe(Source source, const Observation &observation);

	// Tapping sets the internal tempo and puts beat 1 of the bar on the
	// series' first tap. Ignored for tempo while an external input drives
	// (it still re-phases the bar on the first tap).
	void tap(uint64_t ns);
	int tapCount() const { return tap_.count(); }

	void setInternalBpm(double bpm, uint64_t ns);
	double internalBpm() const { return internalBpm_; }
	void setQuantum(int quantum) { timeline_.setQuantum(quantum); }
	// Moves the phase by `beats`, e.g. a nudge button.
	void nudge(double beats) { timeline_.shift(beats); }
	// The beat now becomes beat 1 of a bar.
	void resync(uint64_t ns);

	Snapshot snapshot(uint64_t ns) const;
	const Timeline &timeline() const { return timeline_; }

private:
	Timeline timeline_;
	TapTempo tap_;
	std::optional<Source> mode_;
	std::array<SourceStatus, kSourceCount> status_{};
	double internalBpm_ = kDefaultBpm;
};

// --- Quantizing ----------------------------------------------------------------

// The first multiple of `interval` beats at or after `beat` (a hair before
// counts as on it).
double nextBoundary(double beat, double interval);
// True if a multiple of `interval` lies in (from, to].
bool crossed(double from, double to, double interval);

// Musical lengths offered in the UI, in beats: 1/16 .. 32.
struct Division {
	double beats;
	const char *label;
};
extern const std::array<Division, 11> kDivisions;

// --- Modulators ----------------------------------------------------------------

enum class Shape {
	Sine,
	Triangle,
	SawUp,
	SawDown,
	Square,
	Pulse,        // 1 on the beat, decaying to 0 (a flash)
	Random,       // a new random level each period (sample and hold)
	SmoothRandom, // random levels joined by smooth curves
};
constexpr int kShapeCount = 8;

const char *shapeKey(Shape shape);
const char *shapeLabel(Shape shape);
std::optional<Shape> shapeFromKey(std::string_view key);

struct Lfo {
	Shape shape = Shape::Sine;
	double periodBeats = 1.0;
	double phase = 0.0; // offset as a fraction of the period
	double width = 0.5; // Square: time high; Pulse: decay length (fractions of the period)
	uint32_t seed = 0;  // Random shapes: different seeds give different sequences
};

// The LFO's level at a timeline beat, 0..1.
double lfoValue(const Lfo &lfo, double beat);

// --- Clips -------------------------------------------------------------------

// A looping clip's musical layout, in seconds of the media.
struct LoopSpec {
	double clipBpm = 0.0;   // the clip's own tempo; 0 = unknown
	double loopStart = 0.0;
	double loopEnd = 0.0;   // 0 or <= start = the whole media
	double downbeat = 0.0;  // where beat 1 is, inside the loop
	double loopBeats = 0.0; // beats in one loop; 0 = from length and clipBpm
	double duration = 0.0;  // media length
};

// Beats in one loop: loopBeats, else the loop length at clipBpm rounded to
// a whole beat (at least 1); 0 if the tempo is unknown.
double loopBeats(const LoopSpec &spec);

// Phase lock: the media time to show at timeline `beat` so the clip's
// downbeat lands on `launchBeat` and every loop after it. Nullopt if the
// clip has no tempo.
std::optional<double> lockedPosition(const LoopSpec &spec, double beat, double launchBeat);

// Speed follow: playback rate so the clip plays at `bpm`. 1 without a
// clip tempo. Clamped to [0.1, 8].
double speedRatio(double bpm, double clipBpm, double multiplier = 1.0);

} // namespace pm::tempo
