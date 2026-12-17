#pragma once

// Audio analysis for modulation: turns audio into per-band levels that
// drive layer and effect parameters. No OBS or Qt dependency.
//
//   SpectrumAnalyzer   mono samples in, a power spectrum every ~10 ms out
//                      (a SpectrumFrame). One analyzer serves any number
//                      of consumers, each of which picks its own band, so
//                      crossovers can differ per consumer.
//   EnvelopeFollower   gain, gate, then attack and release on a band level.
//   OnsetDetector      peak triggers: a band jumping above its recent level.
//   AudioModulator     one band (or its onsets) -> a 0..1 control value.
//   Shaper             amount, curve and smoothing on any 0..1 value, shared
//                      by audio and beat modulators.
//
// Levels are 0..1: -60 dBFS .. 0 dBFS of the band's power (like
// BandLevels in core/beat-detect.hpp, which this extends to arbitrary
// bands). A gain of +6 dB therefore adds 0.1 to a level.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace pm::audio {

constexpr double kFloorDb = -60.0;
constexpr double kMinHz = 20.0;
constexpr double kMaxHz = 20000.0;

// Mean-square power -> 0..1 on the -60..0 dB scale.
double powerToLevel(double meanSquare);

// --- Spectrum ------------------------------------------------------------------

struct SpectrumFrame {
	uint64_t index = 0;  // frames since reset, from 1
	double binHz = 0.0;  // bin spacing
	// Mean-square power per bin (0 .. Nyquist), scaled so a full-scale sine
	// sums to 0.5 over its bins.
	std::vector<float> power;

	// Power in [loHz, hiHz): bins overlapping the range count by the
	// fraction of the bin inside it, so crossovers move smoothly.
	double bandPower(double loHz, double hiHz) const;
	double bandLevel(double loHz, double hiHz) const { return powerToLevel(bandPower(loHz, hiHz)); }
};

class SpectrumAnalyzer {
public:
	explicit SpectrumAnalyzer(double sampleRate = 48000.0);

	// Forgets everything; a new sample rate takes effect.
	void reset(double sampleRate);
	double sampleRate() const { return sampleRate_; }
	double frameSeconds() const { return (double)hop_ / sampleRate_; }

	// Feeds mono samples (any block size); `onFrame` is called for each
	// frame completed. The frame is only valid during the call.
	void process(const float *samples, size_t count, const std::function<void(const SpectrumFrame &)> &onFrame);

private:
	double sampleRate_ = 48000.0;
	size_t hop_ = 480;
	size_t fftSize_ = 2048;
	double powerScale_ = 1.0;
	std::vector<float> input_; // circular, the last fftSize_ samples
	size_t write_ = 0;
	size_t untilFrame_ = 0;
	uint64_t frames_ = 0;
	std::vector<double> window_, re_, im_;
	SpectrumFrame frame_;
};

// The usual three bands.
enum class Band { Lows, Mids, Highs, Overall, Custom };

struct BandRange {
	double loHz = kMinHz;
	double hiHz = kMaxHz;
};

// The range of a band for crossovers at `lowCut` and `highCut` Hz (lows
// below the first, mids between, highs above), or `custom` for Custom.
// Crossovers are kept in order and inside 20 Hz .. 20 kHz.
BandRange bandRange(Band band, double lowCut, double highCut, BandRange custom = {});

// Keys for saving: "lows", "mids", "highs", "overall", "custom".
const char *bandKey(Band band);
const char *bandLabel(Band band);
Band bandFromKey(const char *key, Band fallback = Band::Lows);

// --- Envelope ------------------------------------------------------------------

struct EnvelopeConfig {
	double attackMs = 5.0;
	double releaseMs = 150.0;
	double gainDb = 0.0; // added before the gate
	double gate = 0.0;   // 0..1: levels under this are 0, the rest rescaled to 0..1
};

class EnvelopeFollower {
public:
	void configure(const EnvelopeConfig &config) { config_ = config; }
	const EnvelopeConfig &config() const { return config_; }
	void reset() { value_ = 0.0; }
	// Steps by `dt` seconds with a band level, 0..1; returns the envelope.
	double process(double level, double dt);
	double value() const { return value_; }

	// Gain and gate alone.
	static double condition(double level, const EnvelopeConfig &config);

private:
	EnvelopeConfig config_;
	double value_ = 0.0;
};

// --- Onsets --------------------------------------------------------------------

class OnsetDetector {
public:
	// 0..1: higher fires on smaller jumps.
	void setSensitivity(double sensitivity);
	void reset();
	// Steps with a (conditioned) band level; true when a peak starts.
	bool process(double level, double dt);

private:
	double rise_ = 0.13;
	double average_ = 0.0;
	double previous_ = 0.0;
	double sinceLast_ = 1.0;
	double age_ = 0.0;
	bool primed_ = false;
};

// --- Modulator -----------------------------------------------------------------

struct ModulatorConfig {
	BandRange range;
	bool onset = false;        // follow peaks instead of the level
	EnvelopeConfig envelope;   // for onsets, releaseMs is how long a peak takes to fade
	double onsetSensitivity = 0.5;
};

// One band of a SpectrumFrame as a 0..1 control value.
class AudioModulator {
public:
	void configure(const ModulatorConfig &config);
	const ModulatorConfig &config() const { return config_; }
	void reset();
	// Steps with the next frame; `dt` is the time since the last.
	void process(const SpectrumFrame &frame, double dt);
	// The control value, 0..1.
	double value() const { return value_; }
	// The band's level, before gain and gate, for meters.
	double level() const { return level_; }

private:
	ModulatorConfig config_;
	EnvelopeFollower follower_;
	OnsetDetector onsets_;
	double value_ = 0.0;
	double level_ = 0.0;
};

// --- Shaping -------------------------------------------------------------------

struct ShapeConfig {
	double amount = 1.0;     // 0..2: scales the value; over 1 can clip at 1
	double curve = 0.0;      // -1..1: 0 linear; above, eases in (small values stay small);
				 // below, eases out
	double smoothingMs = 0.0; // one-pole smoothing, 0 = none
};

class Shaper {
public:
	void configure(const ShapeConfig &config) { config_ = config; }
	void reset() { primed_ = false; }
	// A 0..1 value in, a 0..1 value out. The first call jumps to the value.
	double process(double value, double dt);
	double value() const { return value_; }

	static double applyCurve(double x, double curve);

private:
	ShapeConfig config_;
	double value_ = 0.0;
	bool primed_ = false;
};

} // namespace pm::audio
