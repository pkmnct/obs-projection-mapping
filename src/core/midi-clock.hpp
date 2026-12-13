#pragma once

// MIDI clock: follows the 24 ppqn clock that mixers, CDJs, drum machines
// and DAWs send, and turns it into tempo observations.
//
//   0xF8 clock        24 per beat; the tempo is fitted over the last few
//                     beats, so pulse jitter (WinMM: a millisecond or two)
//                     does not wobble it; a tempo change is followed
//                     within a beat
//   0xFA start        the next clock is beat 1 of a bar
//   0xFB continue     carries on from the song position
//   0xFC stop         the position holds until start or continue
//   0xF2 song position in MIDI beats (16ths); the bar position is known
//
// Without start or a song position (a mixer that only sends clock, or
// joining mid-song) beats are counted from the first clock, and their bar
// position is left to the engine. No OBS, Qt or MIDI library dependency.

#include "core/tempo.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <span>

namespace pm::tempo {

class MidiClock {
public:
	static constexpr int kPulsesPerBeat = 24;
	// Pulses in the tempo fit: four beats.
	static constexpr int kWindow = 4 * kPulsesPerBeat;
	// Pulses before a tempo is reported.
	static constexpr int kMinPulses = 12;
	// A pause this long (longer than a pulse at kMinBpm) restarts the fit.
	static constexpr double kGapSeconds = 0.3;
	// The last kRecent pulses' tempo differing from the fit by more than
	// kChangeRatio is a tempo change: the fit restarts from them.
	static constexpr int kRecent = kPulsesPerBeat / 2;
	static constexpr double kChangeRatio = 0.015;

	// One realtime or song position message (status byte first) received at
	// `ns`. Returns what to report: on every clock once the tempo is known
	// (with `beat` every 24 pulses while playing), and on stop.
	std::optional<Observation> feed(std::span<const uint8_t> bytes, uint64_t ns);

	// Beats per bar, for beatInBar.
	void setBeatsPerBar(int beats);
	// Forgets everything (port changed).
	void reset();

	std::optional<double> bpm() const;
	bool playing() const { return playing_; }
	// Clocks received at all, and when the last one came.
	bool receiving() const { return lastClockNs_ != 0; }
	uint64_t lastClockNs() const { return lastClockNs_; }
	// Position in pulses since song start, if known (after start or a song
	// position pointer).
	std::optional<int64_t> position() const { return positionKnown_ ? std::optional<int64_t>(pulse_) : std::nullopt; }

private:
	std::optional<Observation> clock(uint64_t ns);
	void restartFit();
	// Least-squares fit of the stored pulse times: seconds per pulse, and
	// the fitted time of the newest pulse.
	bool fit(int count, double &interval, double &newest) const;

	int beatsPerBar_ = kDefaultQuantum;

	// Pulse times, a ring of the last kWindow.
	std::array<uint64_t, kWindow> times_{};
	int stored_ = 0;
	int next_ = 0;
	std::optional<double> interval_; // seconds per pulse, from the fit

	uint64_t lastClockNs_ = 0;
	bool playing_ = true;     // until a stop says otherwise
	bool positionKnown_ = false;
	int64_t pulse_ = 0;       // position of the next clock, in pulses
};

} // namespace pm::tempo
