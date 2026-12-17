#pragma once

// Beat detection: finds the beat in live audio for the tempo clock and
// measures band levels for modulators. Fed mono samples as they arrive.
//
//   Onsets     a small FFT every 5 ms; spectral flux over log-spaced bands,
//              weighted toward the low end (kicks, bass), is the onset
//              strength envelope.
//   Tempo      autocorrelation of the last 8 s of the envelope, scored at
//              each tempo's beat and its multiples (1-4 beats apart), with
//              a mild preference for tempos near 120 so that half and
//              double tempo fold into the range.
//   Phase      a beat grid at that tempo, pulled onto the strongest onset
//              near each predicted beat and re-found from scratch when the
//              onsets keep landing elsewhere.
//
// Beats are reported once they have passed (about a tenth of a beat late),
// with the time they happened. Times are monotonic nanoseconds, like
// core/tempo.hpp. No OBS or Qt dependency.

#include <cstddef>
#include <cstdint>
#include <vector>

namespace pm::tempo {

struct BeatEvent {
	uint64_t ns = 0;         // when the beat happened
	double bpm = 0.0;
	double confidence = 0.0; // 0..1: how sure the tracker is of tempo and phase
};

// Levels, 0..1: -60 dBFS .. 0 dBFS of each band's RMS, fast up, slower down.
struct BandLevels {
	double low = 0.0;  // below 200 Hz: kick, bass
	double mid = 0.0;  // 200 Hz .. 2 kHz
	double high = 0.0; // above 2 kHz: hats, cymbals
	double overall = 0.0;
};

class BeatDetector {
public:
	struct Config {
		double minBpm = 70.0; // tempos are reported in [minBpm, maxBpm)
		double maxBpm = 180.0;
	};

	explicit BeatDetector(double sampleRate = 48000.0);
	BeatDetector(double sampleRate, Config config);

	// Forgets everything; a new sample rate takes effect.
	void reset(double sampleRate);
	double sampleRate() const { return sampleRate_; }

	// Feeds mono samples; `ns` is the time of the first one. Beats found
	// are appended to `beats`. Blocks may be any size. Timestamps are
	// followed loosely (sample counting, slowly pulled onto them), so
	// jitter doesn't move the beats; a jump over 100 ms restarts the clock,
	// and a gap over 2 s forgets the beat.
	void process(const float *samples, size_t count, uint64_t ns, std::vector<BeatEvent> &beats);

	// The tempo, or 0 until one is found.
	double bpm() const { return bpm_; }
	double confidence() const { return confidence_; }
	BandLevels levels() const { return levels_; }

private:
	void analyzeFrame();
	void estimateTempo();
	void trackBeats(std::vector<BeatEvent> &beats);
	double envAt(double frame) const;
	double searchWindow() const;
	double gridScore(double last) const;
	double combPhase(double end, double *score, double *mean) const;
	uint64_t frameNs(double frame) const;
	void forgetBeat();

	double sampleRate_ = 48000.0;
	Config config_;

	// Framing: hop_ samples apart, fftSize_ long.
	size_t hop_ = 240;
	size_t fftSize_ = 512;
	double frameRate_ = 200.0;
	std::vector<float> input_; // the last fftSize_ samples, oldest first
	size_t untilFrame_ = 0;     // samples to go before the next frame
	std::vector<double> window_;
	std::vector<double> re_, im_;
	double powerScale_ = 0.0;
	std::vector<int> bandOf_;   // FFT bin -> onset band, -1 = unused
	std::vector<int> binsInBand_;
	std::vector<double> bandPower_, lastBandDb_;

	// Clock: sample counting anchored to the timestamps.
	bool clockSet_ = false;
	uint64_t anchorNs_ = 0;
	double anchorSample_ = 0.0;
	double sampleCount_ = 0.0; // samples fed since reset
	double nsPerSample_ = 0.0;

	// Onset envelope: rings of the last kHistorySeconds, with each frame's
	// time.
	std::vector<double> env_;
	std::vector<uint64_t> frameNs_;
	double envMean_ = 0.0, envDev_ = 0.0;
	int64_t frames_ = 0; // frames analyzed since reset
	int64_t lastTempoFrame_ = 0;
	int64_t quietFrames_ = 0;

	// Tempo and beat tracking.
	double bpm_ = 0.0;
	double period_ = 0.0;     // frames per beat
	double confidence_ = 0.0;
	double tempoScore_ = 0.0; // periodicity of the envelope, 0..1
	double pendingBpm_ = 0.0; // a different tempo, waiting to hold
	int pendingCount_ = 0;
	double contrast_ = 0.0;   // how much the onsets favour the beat's phase, 0..1
	bool tracking_ = false;
	double nextBeat_ = 0.0; // frame of the next beat (fractional)
	double lastBeat_ = 0.0;
	int misplaced_ = 0;     // tempo checks in a row where the grid was off

	BandLevels levels_;
};

} // namespace pm::tempo
