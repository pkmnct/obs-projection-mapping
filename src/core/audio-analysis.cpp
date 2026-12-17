#include "core/audio-analysis.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>

namespace pm::audio {

namespace {

constexpr double kFrameSeconds = 0.010;
constexpr double kWindowSeconds = 0.040; // rounded up to a power of two
constexpr double kHannEnbw = 1.5;        // Hann window noise bandwidth, in bins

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

// One-pole coefficient for a time constant; 1 (jump) for none.
double coefficient(double dt, double ms)
{
	if (ms <= 0.0) {
		return 1.0;
	}
	return 1.0 - std::exp(-dt / (ms / 1000.0));
}

} // namespace

double powerToLevel(double meanSquare)
{
	const double db = 10.0 * std::log10(meanSquare + 1e-12);
	return clamp01((db - kFloorDb) / -kFloorDb);
}

// --- Spectrum ------------------------------------------------------------------

double SpectrumFrame::bandPower(double loHz, double hiHz) const
{
	if (power.empty() || binHz <= 0.0 || hiHz <= loHz) {
		return 0.0;
	}
	// Bin k covers [(k - 0.5), (k + 0.5)) * binHz.
	const double lo = loHz / binHz + 0.5, hi = hiHz / binHz + 0.5;
	const size_t first = (size_t)std::max(0.0, std::floor(lo));
	const size_t last = std::min(power.size(), (size_t)std::ceil(hi));
	double sum = 0.0;
	for (size_t k = first; k < last; ++k) {
		const double covered = std::min(hi, (double)k + 1.0) - std::max(lo, (double)k);
		if (covered > 0.0) {
			sum += (double)power[k] * covered;
		}
	}
	return sum;
}

SpectrumAnalyzer::SpectrumAnalyzer(double sampleRate)
{
	reset(sampleRate);
}

void SpectrumAnalyzer::reset(double sampleRate)
{
	sampleRate_ = sampleRate > 1000.0 ? sampleRate : 48000.0;
	hop_ = std::max<size_t>(1, (size_t)std::lround(sampleRate_ * kFrameSeconds));
	fftSize_ = nextPow2((size_t)std::ceil(sampleRate_ * kWindowSeconds));
	input_.assign(fftSize_, 0.0f);
	write_ = 0;
	untilFrame_ = hop_;
	frames_ = 0;
	window_.resize(fftSize_);
	double sum = 0.0;
	for (size_t i = 0; i < fftSize_; ++i) {
		window_[i] = 0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * (double)i / (double)fftSize_);
		sum += window_[i];
	}
	// A sine of amplitude A has |X| = A * sum / 2 at its peak bin, and its
	// power A^2 / 2 is spread over kHannEnbw bins' worth of |X|^2.
	powerScale_ = 2.0 / (sum * sum * kHannEnbw);
	re_.assign(fftSize_, 0.0);
	im_.assign(fftSize_, 0.0);
	frame_ = {};
	frame_.binHz = sampleRate_ / (double)fftSize_;
	frame_.power.assign(fftSize_ / 2 + 1, 0.0f);
}

void SpectrumAnalyzer::process(const float *samples, size_t count,
			       const std::function<void(const SpectrumFrame &)> &onFrame)
{
	for (size_t i = 0; i < count; ++i) {
		input_[write_] = samples[i];
		write_ = (write_ + 1) % fftSize_;
		if (--untilFrame_ > 0) {
			continue;
		}
		untilFrame_ = hop_;
		// write_ is now the oldest sample.
		for (size_t j = 0; j < fftSize_; ++j) {
			re_[j] = (double)input_[(write_ + j) % fftSize_] * window_[j];
			im_[j] = 0.0;
		}
		fft(re_, im_);
		for (size_t k = 0; k < frame_.power.size(); ++k) {
			frame_.power[k] = (float)((re_[k] * re_[k] + im_[k] * im_[k]) * powerScale_);
		}
		frame_.index = ++frames_;
		if (onFrame) {
			onFrame(frame_);
		}
	}
}

// --- Bands ---------------------------------------------------------------------

BandRange bandRange(Band band, double lowCut, double highCut, BandRange custom)
{
	lowCut = std::clamp(lowCut, kMinHz, kMaxHz);
	highCut = std::clamp(highCut, lowCut, kMaxHz);
	switch (band) {
	case Band::Lows:
		return {kMinHz, lowCut};
	case Band::Mids:
		return {lowCut, highCut};
	case Band::Highs:
		return {highCut, kMaxHz};
	case Band::Overall:
		return {kMinHz, kMaxHz};
	case Band::Custom:
		break;
	}
	// A range typed backwards is the same range, not an empty one.
	if (custom.hiHz < custom.loHz) {
		std::swap(custom.loHz, custom.hiHz);
	}
	custom.loHz = std::clamp(custom.loHz, kMinHz, kMaxHz);
	custom.hiHz = std::clamp(custom.hiHz, custom.loHz, kMaxHz);
	return custom;
}

namespace {
struct BandInfo {
	Band band;
	const char *key;
	const char *label;
};
constexpr BandInfo kBands[] = {
	{Band::Lows, "lows", "Lows (kick, bass)"},
	{Band::Mids, "mids", "Mids"},
	{Band::Highs, "highs", "Highs (hats, cymbals)"},
	{Band::Overall, "overall", "Everything"},
	{Band::Custom, "custom", "Custom frequency range"},
};
} // namespace

const char *bandKey(Band band)
{
	for (const BandInfo &info : kBands) {
		if (info.band == band) {
			return info.key;
		}
	}
	return "lows";
}

const char *bandLabel(Band band)
{
	for (const BandInfo &info : kBands) {
		if (info.band == band) {
			return info.label;
		}
	}
	return "";
}

Band bandFromKey(const char *key, Band fallback)
{
	for (const BandInfo &info : kBands) {
		if (key && std::strcmp(key, info.key) == 0) {
			return info.band;
		}
	}
	return fallback;
}

// --- Envelope ------------------------------------------------------------------

double EnvelopeFollower::condition(double level, const EnvelopeConfig &config)
{
	double x = clamp01(level + config.gainDb / -kFloorDb);
	const double gate = std::clamp(config.gate, 0.0, 0.99);
	if (x <= gate) {
		return 0.0;
	}
	return clamp01((x - gate) / (1.0 - gate));
}

double EnvelopeFollower::process(double level, double dt)
{
	const double target = condition(level, config_);
	const double ms = target > value_ ? config_.attackMs : config_.releaseMs;
	value_ += (target - value_) * coefficient(dt, ms);
	return value_;
}

// --- Onsets --------------------------------------------------------------------

namespace {
constexpr double kOnsetAverageMs = 250.0;
constexpr double kRefractorySeconds = 0.08;
constexpr double kWarmUpSeconds = 0.4; // after a reset, the average settles before onsets count
} // namespace

void OnsetDetector::setSensitivity(double sensitivity)
{
	// A kick over a bed of music rises 0.15..0.3 on the level scale.
	rise_ = 0.03 + 0.25 * (1.0 - clamp01(sensitivity));
}

void OnsetDetector::reset()
{
	average_ = previous_ = 0.0;
	sinceLast_ = 1.0;
	age_ = 0.0;
	primed_ = false;
}

bool OnsetDetector::process(double level, double dt)
{
	if (!primed_) {
		primed_ = true;
		average_ = previous_ = level;
		return false;
	}
	sinceLast_ += dt;
	age_ += dt;
	const bool fired = age_ >= kWarmUpSeconds && level - average_ > rise_ && level > previous_ && sinceLast_ >= kRefractorySeconds;
	if (fired) {
		sinceLast_ = 0.0;
	}
	// The average lags, so a held note stops counting as a rise.
	average_ += (level - average_) * coefficient(dt, kOnsetAverageMs);
	previous_ = level;
	return fired;
}

// --- Modulator -----------------------------------------------------------------

void AudioModulator::configure(const ModulatorConfig &config)
{
	config_ = config;
	follower_.configure(config.envelope);
	onsets_.setSensitivity(config.onsetSensitivity);
}

void AudioModulator::reset()
{
	follower_.reset();
	onsets_.reset();
	value_ = level_ = 0.0;
}

void AudioModulator::process(const SpectrumFrame &frame, double dt)
{
	level_ = frame.bandLevel(config_.range.loHz, config_.range.hiHz);
	if (config_.onset) {
		const double conditioned = EnvelopeFollower::condition(level_, config_.envelope);
		if (onsets_.process(conditioned, dt)) {
			value_ = 1.0;
		} else {
			const double fade = std::max(config_.envelope.releaseMs, 1.0) / 1000.0;
			value_ = std::max(0.0, value_ - dt / fade);
		}
		return;
	}
	value_ = follower_.process(level_, dt);
}

// --- Shaping -------------------------------------------------------------------

double Shaper::applyCurve(double x, double curve)
{
	x = clamp01(x);
	// 4^curve: 1 at 0, 4 at +1 (small values stay small), 1/4 at -1.
	return std::pow(x, std::pow(4.0, std::clamp(curve, -1.0, 1.0)));
}

double Shaper::process(double value, double dt)
{
	const double shaped = clamp01(applyCurve(value, config_.curve) * std::clamp(config_.amount, 0.0, 2.0));
	if (!primed_) {
		primed_ = true;
		value_ = shaped;
	} else {
		value_ += (shaped - value_) * coefficient(dt, config_.smoothingMs);
	}
	return value_;
}

} // namespace pm::audio
