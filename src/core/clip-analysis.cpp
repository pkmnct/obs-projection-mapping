#include "core/clip-analysis.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace pm::clip {

namespace {

// A pixel counts as an edge when its gradient (|dx| + |dy| of brightness)
// is over this.
constexpr int kEdgeThreshold = 64;

// Tempo peaks are weighed by a prior centred here, one octave wide; of
// near-equal ones the faster wins (octave errors).
constexpr double kPriorBpm = 120.0;
constexpr double kPeakTolerance = 0.85;
// Near-equal loop seams, in typical frame steps: the longest loop wins.
constexpr double kSeamTolerance = 0.2;
// Steps that brighten the picture count this much more for the downbeat.
constexpr double kOnsetWeight = 1.5;
// A seam worse than this (in typical frame steps) is no loop: the whole
// clip is used.
constexpr double kMaxSeamCost = 2.0;

// Linear interpolation into `signal`; 0 outside it.
double sampleAt(const std::vector<double> &signal, double x)
{
	if (x < 0.0 || signal.empty()) {
		return 0.0;
	}
	const auto i = (size_t)x;
	if (i + 1 >= signal.size()) {
		return i < signal.size() ? signal[i] : 0.0;
	}
	const double f = x - (double)i;
	return signal[i] * (1.0 - f) + signal[i + 1] * f;
}

// Normalised autocorrelation r[lag] for lags 0..maxLag (r[0] = 1), of the
// signal with its mean removed. Each lag is averaged over its overlap.
std::vector<double> autocorrelation(const std::vector<double> &signal, size_t maxLag)
{
	const size_t n = signal.size();
	std::vector<double> r(maxLag + 1, 0.0);
	if (n < 2) {
		return r;
	}
	double mean = 0.0;
	for (double v : signal) {
		mean += v;
	}
	mean /= (double)n;
	std::vector<double> x(n);
	for (size_t i = 0; i < n; ++i) {
		x[i] = signal[i] - mean;
	}
	for (size_t lag = 0; lag <= maxLag && lag < n; ++lag) {
		double sum = 0.0;
		for (size_t i = 0; i + lag < n; ++i) {
			sum += x[i] * x[i + lag];
		}
		r[lag] = sum / (double)(n - lag);
	}
	if (r[0] <= 0.0) {
		return std::vector<double>(maxLag + 1, 0.0);
	}
	const double zero = r[0];
	for (double &v : r) {
		v /= zero;
	}
	return r;
}

// The peak of r near `lag` (within one sample), refined with a parabola
// through its neighbours.
double refinePeak(const std::vector<double> &r, double lag)
{
	auto i = (size_t)std::lround(lag);
	if (i < 1 || i + 1 >= r.size()) {
		return lag;
	}
	if (r[i - 1] > r[i] && i >= 2) {
		--i;
	} else if (r[i + 1] > r[i] && i + 2 < r.size()) {
		++i;
	}
	const double a = r[i - 1], b = r[i], c = r[i + 1];
	const double denom = a - 2.0 * b + c;
	const double offset = denom < 0.0 ? std::clamp(0.5 * (a - c) / denom, -0.5, 0.5) : 0.0;
	return (double)i + offset;
}

} // namespace

Features frameFeatures(const uint8_t *rgb, int width, int height, int stride)
{
	Features f{};
	if (!rgb || width <= 0 || height <= 0) {
		return f;
	}
	std::vector<int> gray((size_t)width * (size_t)height);
	double sum = 0.0, sumSq = 0.0;
	for (int y = 0; y < height; ++y) {
		const uint8_t *row = rgb + (size_t)y * (size_t)stride;
		for (int x = 0; x < width; ++x) {
			const int r = row[3 * x], g = row[3 * x + 1], b = row[3 * x + 2];
			const int v = (299 * r + 587 * g + 114 * b) / 1000;
			gray[(size_t)y * (size_t)width + (size_t)x] = v;
			sum += v;
			sumSq += (double)v * v;
			f[(size_t)(v * kHistogramBins / 256)] += 1.0f;

			const int hi = std::max({r, g, b});
			const int lo = std::min({r, g, b});
			const int chroma = hi - lo;
			const int saturation = hi > 0 ? chroma * 255 / hi : 0;
			double hue = 0.0;
			if (chroma > 0) {
				if (hi == r) {
					hue = 60.0 * std::fmod((double)(g - b) / chroma + 6.0, 6.0);
				} else if (hi == g) {
					hue = 60.0 * ((double)(b - r) / chroma + 2.0);
				} else {
					hue = 60.0 * ((double)(r - g) / chroma + 4.0);
				}
			}
			const int hueBin = std::min(kHistogramBins - 1, (int)(hue / 360.0 * kHistogramBins));
			f[(size_t)(kHistogramBins + hueBin)] += 1.0f;
			f[(size_t)(2 * kHistogramBins + saturation * kHistogramBins / 256)] += 1.0f;
		}
	}

	const double pixels = (double)width * height;
	for (int i = 0; i < 3 * kHistogramBins; ++i) {
		f[(size_t)i] = (float)(f[(size_t)i] / pixels);
	}

	int edges = 0;
	for (int y = 0; y + 1 < height; ++y) {
		for (int x = 0; x + 1 < width; ++x) {
			const int v = gray[(size_t)y * (size_t)width + (size_t)x];
			const int dx = gray[(size_t)y * (size_t)width + (size_t)x + 1] - v;
			const int dy = gray[(size_t)(y + 1) * (size_t)width + (size_t)x] - v;
			if (std::abs(dx) + std::abs(dy) > kEdgeThreshold) {
				++edges;
			}
		}
	}
	const double mean = sum / pixels;
	f[3 * kHistogramBins] = (float)(edges / pixels);
	f[3 * kHistogramBins + 1] = (float)(mean / 255.0);
	f[3 * kHistogramBins + 2] = (float)(std::max(0.0, sumSq / pixels - mean * mean) / (255.0 * 255.0));
	return f;
}

double featureDistance(const Features &a, const Features &b)
{
	double sum = 0.0;
	for (size_t i = 0; i < a.size(); ++i) {
		const double d = (double)a[i] - b[i];
		sum += d * d;
	}
	return std::sqrt(sum);
}

std::vector<double> changeSignal(const std::vector<Features> &frames)
{
	std::vector<double> change;
	if (frames.size() < 2) {
		return change;
	}
	change.reserve(frames.size() - 1);
	double peak = 0.0;
	for (size_t i = 0; i + 1 < frames.size(); ++i) {
		change.push_back(featureDistance(frames[i], frames[i + 1]));
		peak = std::max(peak, change.back());
	}
	if (peak > 0.0) {
		for (double &v : change) {
			v /= peak;
		}
	}
	return change;
}

std::vector<double> onsetSignal(const std::vector<Features> &frames)
{
	std::vector<double> onset = changeSignal(frames);
	constexpr size_t kMean = 3 * kHistogramBins + 1;
	for (size_t i = 0; i < onset.size(); ++i) {
		if (frames[i + 1][kMean] > frames[i][kMean]) {
			onset[i] *= kOnsetWeight;
		}
	}
	return onset;
}

TempoEstimate detectTempo(const std::vector<double> &change, double rate, double minBpm, double maxBpm)
{
	TempoEstimate result;
	if (rate <= 0.0 || minBpm <= 0.0 || maxBpm <= minBpm || change.size() < 8) {
		return result;
	}
	// At least two periods must fit, so the longest lag is half the signal.
	const size_t maxLag = change.size() / 2;
	const double lagLo = rate * 60.0 / maxBpm;
	const double lagHi = std::min(rate * 60.0 / minBpm, (double)maxLag - 1.0);
	if (lagHi < std::max(1.0, lagLo)) {
		return result;
	}
	const std::vector<double> r = autocorrelation(change, maxLag);

	struct Peak {
		size_t lag;
		double value;
	};
	std::vector<Peak> peaks;
	const auto first = (size_t)std::max(1.0, std::floor(lagLo));
	const auto last = (size_t)std::ceil(lagHi);
	for (size_t lag = first; lag <= last && lag + 1 < r.size(); ++lag) {
		if (r[lag] > 0.0 && r[lag] >= r[lag - 1] && r[lag] > r[lag + 1]) {
			peaks.push_back({lag, r[lag]});
		}
	}
	if (peaks.empty()) {
		return result;
	}
	// Peaks at 2x, 3x the period are as strong as the period itself, and
	// accents make the bar stronger than the beat: weigh peaks by a tempo
	// prior, then take the fastest near-best one.
	auto weighed = [&](const Peak &p) {
		const double octaves = std::log2(rate * 60.0 / (double)p.lag / kPriorBpm);
		return p.value * std::exp(-0.5 * octaves * octaves);
	};
	double best = 0.0;
	for (const Peak &p : peaks) {
		best = std::max(best, weighed(p));
	}
	const Peak *chosen = nullptr;
	for (const Peak &p : peaks) {
		if (weighed(p) >= best * kPeakTolerance) {
			chosen = &p;
			break;
		}
	}

	// Refine the period from its multiples: the k-th peak gives k times
	// the precision.
	double period = refinePeak(r, (double)chosen->lag);
	double weight = 1.0;
	double sum = period;
	for (int k = 2; k * period + 1.0 < (double)r.size(); ++k) {
		const double at = refinePeak(r, k * period);
		const auto i = (size_t)std::lround(at);
		if (i >= r.size() || r[i] < chosen->value * 0.5) {
			break;
		}
		sum += at;
		weight += k;
		period = sum / weight;
	}
	const double bpm = rate * 60.0 / period;
	if (bpm < minBpm * 0.98 || bpm > maxBpm * 1.02) {
		return result;
	}
	result.bpm = bpm;
	result.confidence = std::clamp(chosen->value, 0.0, 1.0);
	return result;
}

LoopEstimate detectLoop(const std::vector<Features> &frames, int minFrames, int window)
{
	const int n = (int)frames.size();
	LoopEstimate result;
	result.end = n;
	if (n < 3) {
		return result;
	}
	std::vector<double> steps;
	steps.reserve((size_t)n - 1);
	for (int i = 0; i + 1 < n; ++i) {
		steps.push_back(featureDistance(frames[(size_t)i], frames[(size_t)i + 1]));
	}
	std::nth_element(steps.begin(), steps.begin() + (ptrdiff_t)steps.size() / 2, steps.end());
	const double step = std::max(1e-9, steps[steps.size() / 2]);

	std::vector<double> costs((size_t)n + 1, 0.0);
	const int from = std::clamp(minFrames, 2, n);
	double best = 1e300;
	for (int end = from; end <= n; ++end) {
		double cost;
		if (end < n) {
			// After frame end - 1 the loop shows frame 0; seamless when the
			// frames from `end` on look like the frames from 0 on.
			const int count = std::min(std::max(1, window), n - end);
			double sum = 0.0;
			for (int k = 0; k < count; ++k) {
				sum += featureDistance(frames[(size_t)(end + k)], frames[(size_t)k]);
			}
			cost = sum / count / step;
		} else {
			// The whole clip: the jump from the last frame to the first
			// against an ordinary step.
			cost = std::max(0.0, featureDistance(frames[(size_t)n - 1], frames[0]) / step - 1.0);
		}
		costs[(size_t)end] = cost;
		best = std::min(best, cost);
	}
	if (best > kMaxSeamCost) {
		result.cost = costs[(size_t)n];
		return result;
	}
	for (int end = n; end >= from; --end) {
		if (costs[(size_t)end] <= best + kSeamTolerance) {
			result.end = end;
			result.cost = costs[(size_t)end];
			break;
		}
	}
	return result;
}

double detectDownbeat(const std::vector<double> &change, double rate, double bpm, int beatsPerBar)
{
	if (change.empty() || rate <= 0.0 || bpm <= 0.0) {
		return 0.0;
	}
	const double period = rate * 60.0 / bpm; // samples per beat
	const double length = (double)change.size();
	if (period >= length) {
		return 0.0;
	}
	auto comb = [&](double phase, double spacing) {
		double sum = 0.0;
		int count = 0;
		for (double x = phase; x < length; x += spacing) {
			sum += sampleAt(change, x);
			++count;
		}
		return count > 0 ? sum / count : 0.0;
	};

	// The beat phase: where a comb of beats collects the most change.
	double phase = 0.0;
	double best = -1.0;
	const double step = std::min(0.25, period / 16.0);
	for (double p = 0.0; p < period; p += step) {
		const double score = comb(p, period);
		if (score > best) {
			best = score;
			phase = p;
		}
	}

	// The bar phase: the beat whose bar-spaced comb is strongest.
	const int bpb = std::max(1, beatsPerBar);
	int downbeat = 0;
	if ((double)bpb * period < length) {
		double bestBar = -1.0;
		for (int j = 0; j < bpb; ++j) {
			const double score = comb(phase + j * period, bpb * period);
			if (score > bestBar + 1e-9) {
				bestBar = score;
				downbeat = j;
			}
		}
	}
	// change[i] is the step into frame i + 1.
	return (phase + downbeat * period + 1.0) / rate;
}

double foldMultiplier(double bpm)
{
	double multiplier = 1.0;
	if (!(bpm > 0.0) || !std::isfinite(bpm)) {
		return multiplier;
	}
	while (bpm * multiplier < 80.0) {
		multiplier *= 2.0;
	}
	while (bpm * multiplier >= 160.0) {
		multiplier /= 2.0;
	}
	return multiplier;
}

double snapTempoToLoop(double bpm, double loopSeconds, double maxChange)
{
	if (bpm <= 0.0 || loopSeconds <= 0.0) {
		return bpm;
	}
	const double beats = std::max(1.0, std::round(loopSeconds * bpm / 60.0));
	const double snapped = beats * 60.0 / loopSeconds;
	return std::abs(snapped - bpm) <= bpm * maxChange ? snapped : bpm;
}

Analysis analyze(const std::vector<Features> &frames, double rate)
{
	Analysis a;
	if (frames.size() < 8 || rate <= 0.0) {
		return a;
	}
	const LoopEstimate loop = detectLoop(frames, std::max(2, (int)std::lround(rate)));
	a.loopStart = 0.0;
	a.loopEnd = loop.end / rate;
	a.loopCost = loop.cost;

	// Tempo and downbeat over the loop only: what plays.
	std::vector<Features> looped(frames.begin(), frames.begin() + loop.end);
	const std::vector<double> change = changeSignal(looped);
	const TempoEstimate tempo = detectTempo(change, rate);
	a.confidence = tempo.confidence;
	if (tempo.bpm > 0.0) {
		a.bpm = snapTempoToLoop(tempo.bpm, a.loopEnd - a.loopStart);
		a.multiplier = foldMultiplier(a.bpm);
		a.downbeat = a.loopStart + detectDownbeat(onsetSignal(looped), rate, a.bpm);
		if (a.downbeat >= a.loopEnd) {
			a.downbeat = a.loopStart;
		}
	}
	return a;
}

} // namespace pm::clip
