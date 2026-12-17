#include "core/beat-detect.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace pm::tempo {

namespace {

constexpr double kHopSeconds = 0.005;    // one onset frame every 5 ms
constexpr double kWindowSeconds = 0.010; // FFT window, rounded up to a power of two
constexpr double kHistorySeconds = 8.0;  // envelope kept for the tempo
constexpr double kMinTempoSeconds = 4.0; // envelope needed before a tempo
constexpr double kTempoEverySeconds = 0.25;
constexpr double kPhaseSeconds = 4.0; // envelope used to find the phase
constexpr int kHarmonics = 4;         // beats apart scored per tempo

// Onset bands (Hz) and their weights: the low end (kick, bass) counts most.
constexpr double kBandEdges[] = {30.0, 150.0, 300.0, 600.0, 1200.0, 2400.0, 4800.0, 9600.0, 20000.0};
constexpr double kBandWeights[] = {1.6, 1.4, 1.1, 1.0, 0.9, 0.8, 0.6, 0.5};
constexpr int kBands = 8;
constexpr double kFloorDb = -100.0;

// Level bands (Hz).
constexpr double kLowTop = 200.0;
constexpr double kMidTop = 2000.0;
constexpr double kLevelFloorDb = -60.0;
constexpr double kQuietDb = -60.0;    // overall level below this is silence
constexpr double kQuietSeconds = 0.5; // ... for this long: no beats

// Phase tracking: an onset this close to a predicted beat (a fraction of
// the beat) moves the grid by kPhaseGain of the error.
constexpr double kSearchFraction = 0.12;
constexpr double kPhaseGain = 0.7;

// Timestamps: errors under this are slewed out, over it the clock jumps.
constexpr double kJumpNs = 100e6;
constexpr double kGapNs = 2e9;
constexpr double kSlew = 0.02;

// Where in the window an onset sits when the flux peaks, as a fraction of
// the window from its start (measured on clicks and kicks).
constexpr double kOnsetPosition = 0.47;

size_t nextPow2(size_t n)
{
	size_t p = 1;
	while (p < n) {
		p <<= 1;
	}
	return p;
}

void fft(std::vector<double> &re, std::vector<double> &im)
{
	const size_t n = re.size();
	for (size_t i = 1, j = 0; i < n; ++i) {
		size_t bit = n >> 1;
		for (; j & bit; bit >>= 1) {
			j ^= bit;
		}
		j ^= bit;
		if (i < j) {
			std::swap(re[i], re[j]);
			std::swap(im[i], im[j]);
		}
	}
	for (size_t len = 2; len <= n; len <<= 1) {
		const double angle = -2.0 * std::numbers::pi / (double)len;
		const double wr = std::cos(angle), wi = std::sin(angle);
		for (size_t i = 0; i < n; i += len) {
			double cr = 1.0, ci = 0.0;
			for (size_t k = 0; k < len / 2; ++k) {
				const size_t a = i + k, b = a + len / 2;
				const double tr = re[b] * cr - im[b] * ci;
				const double ti = re[b] * ci + im[b] * cr;
				re[b] = re[a] - tr;
				im[b] = im[a] - ti;
				re[a] += tr;
				im[a] += ti;
				const double next = cr * wr - ci * wi;
				ci = cr * wi + ci * wr;
				cr = next;
			}
		}
	}
}

double clamp01(double x)
{
	return std::clamp(x, 0.0, 1.0);
}

double toDb(double meanSquare)
{
	return 10.0 * std::log10(meanSquare + 1e-12);
}

double levelOf(double meanSquare)
{
	return clamp01((toDb(meanSquare) - kLevelFloorDb) / -kLevelFloorDb);
}

// Fast up, slower down, per 5 ms frame.
double follow(double current, double target)
{
	return current + (target - current) * (target > current ? 0.4 : 0.05);
}

// Tempos near 120 are preferred, gently: this folds half and double tempo
// (which score alike) into the usual range.
double tempoPrior(double bpm)
{
	const double octaves = std::log2(bpm / 120.0);
	return std::exp(-0.5 * octaves * octaves);
}

} // namespace

BeatDetector::BeatDetector(double sampleRate) : BeatDetector(sampleRate, Config{}) {}

BeatDetector::BeatDetector(double sampleRate, Config config) : config_(config)
{
	reset(sampleRate);
}

void BeatDetector::reset(double sampleRate)
{
	sampleRate_ = sampleRate > 1000.0 ? sampleRate : 48000.0;
	hop_ = std::max<size_t>(1, (size_t)std::lround(sampleRate_ * kHopSeconds));
	fftSize_ = nextPow2((size_t)std::ceil(sampleRate_ * kWindowSeconds));
	frameRate_ = sampleRate_ / (double)hop_;
	nsPerSample_ = 1e9 / sampleRate_;

	input_.assign(fftSize_, 0.0f);
	untilFrame_ = fftSize_;
	window_.resize(fftSize_);
	for (size_t i = 0; i < fftSize_; ++i) {
		window_[i] = 0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * (double)i / (double)fftSize_);
	}
	re_.assign(fftSize_, 0.0);
	im_.assign(fftSize_, 0.0);
	// Parseval with the window's energy: band powers come out as the mean
	// square of the signal in that band.
	double windowEnergy = 0.0;
	for (double w : window_) {
		windowEnergy += w * w;
	}
	powerScale_ = 1.0 / ((double)fftSize_ * windowEnergy);
	bandOf_.assign(fftSize_ / 2 + 1, -1);
	binsInBand_.assign(kBands, 0);
	for (size_t k = 1; k <= fftSize_ / 2; ++k) {
		const double hz = (double)k * sampleRate_ / (double)fftSize_;
		for (int b = 0; b < kBands; ++b) {
			if (hz >= kBandEdges[b] && hz < kBandEdges[b + 1]) {
				bandOf_[k] = b;
				++binsInBand_[(size_t)b];
			}
		}
	}
	bandPower_.assign(kBands, 0.0);
	lastBandDb_.assign(kBands, kFloorDb);

	clockSet_ = false;
	anchorNs_ = 0;
	anchorSample_ = 0.0;
	sampleCount_ = 0.0;

	const size_t ring = (size_t)std::ceil((kHistorySeconds + 1.0) * frameRate_);
	env_.assign(ring, 0.0);
	frameNs_.assign(ring, 0);
	frames_ = 0;
	lastTempoFrame_ = 0;
	quietFrames_ = 0;

	bpm_ = 0.0;
	period_ = 0.0;
	confidence_ = 0.0;
	tempoScore_ = 0.0;
	contrast_ = 0.0;
	envMean_ = envDev_ = 0.0;
	pendingBpm_ = 0.0;
	pendingCount_ = 0;
	levels_ = {};
	forgetBeat();
}

void BeatDetector::forgetBeat()
{
	tracking_ = false;
	nextBeat_ = 0.0;
	lastBeat_ = -1e9;
	misplaced_ = 0;
}

void BeatDetector::process(const float *samples, size_t count, uint64_t ns, std::vector<BeatEvent> &beats)
{
	if (!samples || count == 0) {
		return;
	}

	// Follow the timestamps loosely: count samples, slew small errors out,
	// jump on big ones.
	if (!clockSet_) {
		clockSet_ = true;
		anchorNs_ = ns;
		anchorSample_ = sampleCount_;
	} else {
		const double expected = (double)anchorNs_ + (sampleCount_ - anchorSample_) * nsPerSample_;
		const double error = (double)ns - expected;
		if (std::abs(error) > kGapNs) {
			// Stopped and started again: the old beat means nothing now.
			const double rate = sampleRate_;
			reset(rate);
			clockSet_ = true;
			anchorNs_ = ns;
		} else if (std::abs(error) > kJumpNs) {
			anchorNs_ = ns;
			anchorSample_ = sampleCount_;
		} else {
			anchorNs_ = (uint64_t)std::llround((double)anchorNs_ + error * kSlew);
		}
	}

	size_t done = 0;
	while (done < count) {
		const size_t n = std::min(count - done, untilFrame_);
		// Slide the window: drop the oldest n samples, append n new ones.
		std::move(input_.begin() + (std::ptrdiff_t)n, input_.end(), input_.begin());
		std::copy(samples + done, samples + done + n, input_.end() - (std::ptrdiff_t)n);
		done += n;
		sampleCount_ += (double)n;
		untilFrame_ -= n;
		if (untilFrame_ == 0) {
			untilFrame_ = hop_;
			analyzeFrame();
			trackBeats(beats);
		}
	}
}

void BeatDetector::analyzeFrame()
{
	for (size_t i = 0; i < fftSize_; ++i) {
		re_[i] = (double)input_[i] * window_[i];
		im_[i] = 0.0;
	}
	fft(re_, im_);

	std::fill(bandPower_.begin(), bandPower_.end(), 0.0);
	double low = 0.0, mid = 0.0, high = 0.0;
	for (size_t k = 0; k <= fftSize_ / 2; ++k) {
		// One-sided: every bin but DC and Nyquist stands for two.
		const double sides = k == 0 || k == fftSize_ / 2 ? 1.0 : 2.0;
		const double p = (re_[k] * re_[k] + im_[k] * im_[k]) * sides * powerScale_;
		const double hz = (double)k * sampleRate_ / (double)fftSize_;
		(hz < kLowTop ? low : hz < kMidTop ? mid : high) += p;
		if (bandOf_[k] >= 0) {
			bandPower_[(size_t)bandOf_[k]] += p;
		}
	}

	levels_.low = follow(levels_.low, levelOf(low));
	levels_.mid = follow(levels_.mid, levelOf(mid));
	levels_.high = follow(levels_.high, levelOf(high));
	levels_.overall = follow(levels_.overall, levelOf(low + mid + high));
	quietFrames_ = toDb(low + mid + high) < kQuietDb ? quietFrames_ + 1 : 0;

	// Spectral flux of the band levels in dB: rises only, low end first.
	// The first frame has nothing to rise from.
	double flux = 0.0;
	for (size_t b = 0; b < (size_t)kBands; ++b) {
		if (!binsInBand_[b]) {
			continue;
		}
		const double db = std::max(kFloorDb, toDb(bandPower_[b] / binsInBand_[b]));
		if (frames_ > 0) {
			flux += kBandWeights[b] * std::max(0.0, db - lastBandDb_[b]);
		}
		lastBandDb_[b] = db;
	}

	// The frame's time: where an onset that peaks here happened.
	const double position = sampleCount_ - (double)fftSize_ * (1.0 - kOnsetPosition);
	const double ns = (double)anchorNs_ + (position - anchorSample_) * nsPerSample_;
	const size_t slot = (size_t)frames_ % env_.size();
	env_[slot] = flux;
	frameNs_[slot] = (uint64_t)std::max(0.0, ns);
	++frames_;

	if (frames_ - lastTempoFrame_ >= (int64_t)std::lround(kTempoEverySeconds * frameRate_) &&
	    (double)frames_ >= kMinTempoSeconds * frameRate_) {
		lastTempoFrame_ = frames_;
		estimateTempo();
	}
}

double BeatDetector::envAt(double frame) const
{
	const double first = (double)std::max<int64_t>(0, frames_ - (int64_t)env_.size());
	if (frame < first || frame > (double)(frames_ - 1)) {
		return 0.0;
	}
	const auto f0 = (int64_t)std::floor(frame);
	const double t = frame - (double)f0;
	const double a = env_[(size_t)f0 % env_.size()];
	const double b = f0 + 1 < frames_ ? env_[(size_t)(f0 + 1) % env_.size()] : a;
	return a + (b - a) * t;
}

uint64_t BeatDetector::frameNs(double frame) const
{
	auto f0 = (int64_t)std::floor(frame);
	f0 = std::clamp<int64_t>(f0, std::max<int64_t>(0, frames_ - (int64_t)env_.size()), frames_ - 1);
	const double hopNs = (double)hop_ * nsPerSample_;
	const double ns = (double)frameNs_[(size_t)f0 % env_.size()] + (frame - (double)f0) * hopNs;
	return (uint64_t)std::max(0.0, std::round(ns));
}

void BeatDetector::estimateTempo()
{
	const auto history = (int64_t)std::min<double>((double)frames_, kHistorySeconds * frameRate_);
	const int64_t start = frames_ - history;

	// The envelope, smoothed a little (so the peaks interpolate), with
	// outliers clipped (music starting after silence is one huge onset)
	// and its mean removed.
	std::vector<double> x((size_t)history);
	for (int64_t i = 0; i < history; ++i) {
		const double prev = envAt((double)std::max(start, start + i - 1));
		const double next = envAt((double)std::min(frames_ - 1, start + i + 1));
		x[(size_t)i] = 0.25 * prev + 0.5 * envAt((double)(start + i)) + 0.25 * next;
	}
	double mean = 0.0;
	for (int pass = 0; pass < 3; ++pass) {
		double sum = 0.0, squares = 0.0;
		for (double v : x) {
			sum += v;
			squares += v * v;
		}
		mean = sum / (double)history;
		const double dev = std::sqrt(std::max(0.0, squares / (double)history - mean * mean));
		if (pass < 2) {
			const double cap = mean + 4.0 * dev;
			for (double &v : x) {
				v = std::min(v, cap);
			}
		}
	}
	double var = 0.0;
	for (double &v : x) {
		v -= mean;
		var += v * v;
	}
	var /= (double)history;
	envMean_ = mean;
	envDev_ = std::sqrt(var);

	const double longest = frameRate_ * 60.0 / config_.minBpm;
	const auto maxLag = (int64_t)std::min<double>((double)history - frameRate_, kHarmonics * longest + 2.0);
	if (var <= 1e-9 || maxLag < (int64_t)longest + 2) {
		tempoScore_ = 0.0;
		return;
	}
	std::vector<double> acf((size_t)maxLag + 1);
	for (int64_t lag = 0; lag <= maxLag; ++lag) {
		double sum = 0.0;
		for (int64_t i = 0; i + lag < history; ++i) {
			sum += x[(size_t)i] * x[(size_t)(i + lag)];
		}
		acf[(size_t)lag] = sum / (double)(history - lag) / var;
	}
	auto acfAt = [&](double lag) {
		if (lag < 0.0 || lag > (double)maxLag) {
			return 0.0;
		}
		const auto l0 = (int64_t)std::floor(lag);
		const double t = lag - (double)l0;
		const double a = acf[(size_t)l0];
		const double b = l0 < maxLag ? acf[(size_t)(l0 + 1)] : a;
		return a + (b - a) * t;
	};
	// Periodicity at a tempo: the envelope matches itself 1..4 beats later.
	auto periodicity = [&](double bpm) {
		const double lag = frameRate_ * 60.0 / bpm;
		double sum = 0.0;
		int n = 0;
		for (int k = 1; k <= kHarmonics && k * lag <= (double)maxLag; ++k) {
			sum += acfAt(k * lag);
			++n;
		}
		return n ? sum / n : 0.0;
	};

	double best = 0.0, bestScore = -1e9;
	for (double bpm = config_.minBpm; bpm < config_.maxBpm; bpm += 0.1) {
		const double score = periodicity(bpm) * tempoPrior(bpm);
		if (score > bestScore) {
			bestScore = score;
			best = bpm;
		}
	}
	// A strong pulse at twice the tempo: that is the beat (the comb can't
	// tell a tempo from half of it).
	if (best * 2.0 < config_.maxBpm) {
		const double lag = frameRate_ * 60.0 / best;
		if (acfAt(lag / 2.0) > 0.5 * acfAt(lag)) {
			best *= 2.0;
		}
	}
	// Refine without the prior, to a hundredth of a BPM.
	double refined = best, refinedScore = -1e9;
	for (double bpm = best - 0.3; bpm <= best + 0.3; bpm += 0.01) {
		const double score = periodicity(bpm);
		if (score > refinedScore) {
			refinedScore = score;
			refined = bpm;
		}
	}
	tempoScore_ = clamp01(refinedScore);
	if (refinedScore <= 0.05) {
		return; // nothing periodic: keep the last tempo
	}

	// Follow small changes smoothly; take a new tempo once it holds.
	if (bpm_ <= 0.0) {
		bpm_ = refined;
	} else if (std::abs(refined - bpm_) / bpm_ < 0.03) {
		bpm_ += 0.3 * (refined - bpm_);
		pendingCount_ = 0;
	} else if (pendingCount_ > 0 && std::abs(refined - pendingBpm_) / pendingBpm_ < 0.03) {
		pendingBpm_ = refined;
		if (++pendingCount_ >= 3) {
			bpm_ = refined;
			pendingCount_ = 0;
		}
	} else {
		pendingBpm_ = refined;
		pendingCount_ = 1;
	}
	period_ = frameRate_ * 60.0 / bpm_;

	// How much the onsets favour one phase: near 1 for a clear beat, low
	// for noise, where every phase fits about as well.
	const double end = (double)(frames_ - 1) - searchWindow() - 2.0;
	double bestFit = 0.0, meanFit = 0.0;
	const double phase = combPhase(end, &bestFit, &meanFit);
	const double contrast = bestFit > 0.0 ? (bestFit - meanFit) / bestFit : 0.0;
	contrast_ += (contrast - contrast_) * 0.3;
	// Both must be clear of what noise gives (contrast up to about 0.45,
	// periodicity up to about 0.07).
	confidence_ = std::sqrt(clamp01((contrast_ - 0.4) / 0.35) * clamp01((tempoScore_ - 0.04) / 0.12));

	// Is the beat grid still on the onsets? If a clearly better phase keeps
	// showing up, move the grid there.
	if (tracking_) {
		const double gridLast = nextBeat_ - period_ * std::ceil((nextBeat_ - end) / period_);
		double offset = std::fmod(gridLast - phase, period_);
		if (offset < 0.0) {
			offset += period_;
		}
		offset = std::min(offset, period_ - offset);
		if (offset > 0.2 * period_ && gridScore(gridLast) < 0.7 * bestFit) {
			if (++misplaced_ >= 3) {
				double next = phase;
				while (next < lastBeat_ + 0.5 * period_) {
					next += period_;
				}
				nextBeat_ = next;
				misplaced_ = 0;
			}
		} else {
			misplaced_ = 0;
		}
	}
}

double BeatDetector::searchWindow() const
{
	return std::max(3.0, period_ * kSearchFraction);
}

// How well a beat grid with a beat at `last`, and one every period before
// it, fits the onsets of the last few seconds.
double BeatDetector::gridScore(double last) const
{
	const int beats = std::max(2, (int)(kPhaseSeconds * frameRate_ / period_));
	double sum = 0.0;
	for (int j = 0; j < beats; ++j) {
		const double at = last - j * period_;
		sum += std::max({envAt(at - 1.0), envAt(at), envAt(at + 1.0)});
	}
	return sum;
}

// The beat phase that best fits the recent onsets: the frame in
// (end - period, end] whose grid scores highest.
double BeatDetector::combPhase(double end, double *score, double *mean) const
{
	double best = end, bestScore = -1.0, sum = 0.0;
	int n = 0;
	for (double f = end; f > end - period_; f -= 1.0, ++n) {
		const double s = gridScore(f);
		sum += s;
		if (s > bestScore) {
			bestScore = s;
			best = f;
		}
	}
	if (score) {
		*score = bestScore;
	}
	if (mean) {
		*mean = n ? sum / n : 0.0;
	}
	return best;
}

void BeatDetector::trackBeats(std::vector<BeatEvent> &beats)
{
	if (period_ <= 0.0) {
		return;
	}
	const double window = searchWindow();
	const double now = (double)(frames_ - 1);
	if (!tracking_) {
		nextBeat_ = combPhase(now - window - 2.0, nullptr, nullptr) + period_;
		tracking_ = true;
	}

	const bool quiet = (double)quietFrames_ > kQuietSeconds * frameRate_;
	while (now >= nextBeat_ + window + 1.0) {
		// The strongest onset near the predicted beat, favouring the
		// prediction.
		const double predicted = nextBeat_;
		double peak = predicted, peakScore = 0.0;
		const double sigma = window / 2.0;
		for (auto f = (int64_t)std::ceil(predicted - window); (double)f <= predicted + window; ++f) {
			const double d = ((double)f - predicted) / sigma;
			const double s = envAt((double)f) * std::exp(-0.5 * d * d);
			if (s > peakScore) {
				peakScore = s;
				peak = (double)f;
			}
		}
		const double a = envAt(peak - 1.0), b = envAt(peak), c = envAt(peak + 1.0);
		double beat = predicted;
		if (b > envMean_ + 1.5 * envDev_ && b > 0.0) {
			const double denom = a - 2.0 * b + c;
			const double offset = denom < 0.0 ? std::clamp(0.5 * (a - c) / denom, -0.5, 0.5) : 0.0;
			beat += kPhaseGain * (peak + offset - predicted);
		}
		if (!quiet) {
			beats.push_back({frameNs(beat), bpm_, confidence_});
		}
		lastBeat_ = beat;
		nextBeat_ = beat + period_;
	}
	if (quiet) {
		confidence_ = 0.0;
	}
}

} // namespace pm::tempo
