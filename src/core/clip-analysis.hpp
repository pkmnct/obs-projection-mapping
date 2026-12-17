#pragma once

// Clip analysis: finds a clip's visual tempo, a seamless loop and its
// downbeat from a sequence of small frames. A port of the prototype's
// video_analyzer.py, reworked:
//
//   Features   per frame: brightness, hue and saturation histograms,
//              edge density, mean brightness and contrast
//   Change     how far the features move from one frame to the next; cuts,
//              flashes and pulses show up as peaks
//   Tempo      autocorrelation of the change signal; the strongest
//              period, weighed towards 120 BPM so accents on the bar do
//              not halve it
//   Loop       the end frame after which the clip continues best from its
//              start, matched over a window of frames
//   Downbeat   the beat phase whose comb of beats collects the most
//              change, then the beat of the bar with the strongest accent
//
// Frames come from the plugin (FFmpeg); no OBS, Qt or FFmpeg dependency.

#include <array>
#include <cstdint>
#include <vector>

namespace pm::clip {

constexpr int kHistogramBins = 16;
// 3 histograms + edge density, mean brightness, contrast.
constexpr int kFeatureCount = 3 * kHistogramBins + 3;

using Features = std::array<float, kFeatureCount>;

// Features of one RGB24 frame (row stride in bytes).
Features frameFeatures(const uint8_t *rgb, int width, int height, int stride);

// Euclidean distance between two feature vectors.
double featureDistance(const Features &a, const Features &b);

// change[i] = distance(frames[i], frames[i + 1]), normalised to a peak of
// 1. One shorter than the input.
std::vector<double> changeSignal(const std::vector<Features> &frames);

// The change signal with steps that brighten the picture weighed up: a
// flash's onset, not its end, is the beat.
std::vector<double> onsetSignal(const std::vector<Features> &frames);

struct TempoEstimate {
	double bpm = 0.0;        // 0 = none found
	double confidence = 0.0; // normalised autocorrelation at the period, 0..1
};

// Tempo of a change signal sampled at `rate` Hz, between minBpm and maxBpm.
TempoEstimate detectTempo(const std::vector<double> &change, double rate, double minBpm = 30.0,
			  double maxBpm = 200.0);

struct LoopEstimate {
	int end = 0;       // frame index the loop ends before (exclusive)
	double cost = 0.0; // mismatch at the seam, in typical frame steps; 0 = perfect
};

// The best loop end for a loop starting at frame 0, at least `minFrames`
// long. Among near-equal seams the longest loop wins; with no good seam,
// the whole clip.
LoopEstimate detectLoop(const std::vector<Features> &frames, int minFrames, int window = 8);

// Seconds from the start of the change signal to the downbeat: the first
// beat of the bar (`beatsPerBar` beats) at `bpm`.
double detectDownbeat(const std::vector<double> &change, double rate, double bpm, int beatsPerBar = 4);

// The power of two that brings a visual tempo into the usual DJ range,
// [80, 160) BPM: a clip pulsing at 43 BPM plays as 86 with 2.
double foldMultiplier(double bpm);

// Tempo nudged so the loop holds a whole number of beats: measurement
// noise off a clean tempo. Unchanged if that would move it by more than
// `maxChange` (fraction); beat lock rounds the loop to whole beats anyway.
double snapTempoToLoop(double bpm, double loopSeconds, double maxChange = 0.01);

struct Analysis {
	double bpm = 0.0;        // the visual tempo, 0 = none found
	double multiplier = 1.0; // foldMultiplier(bpm)
	double confidence = 0.0;
	double loopStart = 0.0;
	double loopEnd = 0.0; // the end of the best loop; the clip length if it loops whole
	double loopCost = 0.0;
	double downbeat = 0.0;
};

// Everything at once, for frames sampled at `rate` Hz from time 0.
Analysis analyze(const std::vector<Features> &frames, double rate);

} // namespace pm::clip
