#include "core/midi-clock.hpp"

#include <algorithm>
#include <cmath>

namespace pm::tempo {

namespace {

constexpr double kNsPerSecond = 1e9;

// MIDI song position counts MIDI beats, 6 clocks each.
constexpr int kPulsesPerSongBeat = 6;

} // namespace

void MidiClock::setBeatsPerBar(int beats)
{
	beatsPerBar_ = std::clamp(beats, 1, kMaxQuantum);
}

void MidiClock::reset()
{
	restartFit();
	lastClockNs_ = 0;
	playing_ = true;
	positionKnown_ = false;
	pulse_ = 0;
}

void MidiClock::restartFit()
{
	stored_ = 0;
	next_ = 0;
	interval_.reset();
}

std::optional<double> MidiClock::bpm() const
{
	if (!interval_ || *interval_ <= 0.0) {
		return std::nullopt;
	}
	return clampBpm(60.0 / (*interval_ * kPulsesPerBeat));
}

bool MidiClock::fit(int count, double &interval, double &newest) const
{
	count = std::min(count, stored_);
	if (count < 2) {
		return false;
	}
	const int first = (next_ - count + kWindow) % kWindow;
	const uint64_t origin = times_[(size_t)first];
	double sumT = 0.0;
	for (int i = 0; i < count; ++i) {
		sumT += (double)(times_[(size_t)((first + i) % kWindow)] - origin) / kNsPerSecond;
	}
	const double meanX = (count - 1) / 2.0;
	const double meanT = sumT / count;
	double sxt = 0.0, sxx = 0.0;
	for (int i = 0; i < count; ++i) {
		const double t = (double)(times_[(size_t)((first + i) % kWindow)] - origin) / kNsPerSecond;
		sxt += (i - meanX) * (t - meanT);
		sxx += (i - meanX) * (i - meanX);
	}
	interval = sxt / sxx;
	newest = (double)origin / kNsPerSecond + meanT + interval * (count - 1 - meanX);
	return interval > 0.0;
}

std::optional<Observation> MidiClock::clock(uint64_t ns)
{
	// Callbacks are in order, but never let time run backwards.
	ns = std::max(ns, lastClockNs_);
	if (lastClockNs_ != 0 && (double)(ns - lastClockNs_) / kNsPerSecond > kGapSeconds) {
		// The clock paused: the old pulses say nothing about the new tempo,
		// and without a song position the beat count starts again.
		restartFit();
		if (!positionKnown_) {
			pulse_ = 0;
		}
	}
	lastClockNs_ = ns;

	times_[(size_t)next_] = ns;
	next_ = (next_ + 1) % kWindow;
	stored_ = std::min(stored_ + 1, kWindow);

	// A tempo change: the last half beat disagrees with the fit, so fit
	// from there on.
	double interval = 0.0, newest = 0.0;
	if (stored_ > kRecent && interval_) {
		double recent = 0.0, unused = 0.0;
		if (fit(kRecent, recent, unused) && std::abs(recent / *interval_ - 1.0) > kChangeRatio) {
			stored_ = kRecent;
		}
	}
	const bool fitted = fit(stored_, interval, newest);
	if (fitted) {
		interval_ = interval;
	}

	std::optional<Observation> result;
	if (stored_ >= kMinPulses && bpm()) {
		Observation o;
		o.ns = ns;
		o.bpm = bpm();
		o.playing = playing_;
		result = o;
	}

	if (!playing_) {
		return result;
	}
	const int64_t pulse = pulse_++;
	if (result && pulse % kPulsesPerBeat == 0) {
		result->beat = true;
		// The fitted time, not the jittery arrival time.
		if (fitted && stored_ >= kMinPulses) {
			result->ns = (uint64_t)std::llround(newest * kNsPerSecond);
		}
		if (positionKnown_) {
			result->beatInBar = (int)((pulse / kPulsesPerBeat) % beatsPerBar_);
		}
	}
	return result;
}

std::optional<Observation> MidiClock::feed(std::span<const uint8_t> bytes, uint64_t ns)
{
	if (bytes.empty()) {
		return std::nullopt;
	}
	switch (bytes[0]) {
	case 0xF8:
		return clock(ns);
	case 0xFA: // start: the next clock is the song's first
		playing_ = true;
		positionKnown_ = true;
		pulse_ = 0;
		return std::nullopt;
	case 0xFB: // continue from the song position
		playing_ = true;
		return std::nullopt;
	case 0xFC:
		playing_ = false;
		if (bpm() && lastClockNs_ != 0) {
			Observation o;
			o.ns = std::max(ns, lastClockNs_);
			o.bpm = bpm();
			o.playing = false;
			return o;
		}
		return std::nullopt;
	case 0xF2:
		if (bytes.size() >= 3) {
			const int songBeats = (bytes[1] & 0x7F) | ((bytes[2] & 0x7F) << 7);
			pulse_ = (int64_t)songBeats * kPulsesPerSongBeat;
			positionKnown_ = true;
		}
		return std::nullopt;
	default:
		return std::nullopt;
	}
}

} // namespace pm::tempo
