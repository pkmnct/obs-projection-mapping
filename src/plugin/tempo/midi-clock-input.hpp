#pragma once

// MIDI clock as a tempo input: a 24 ppqn clock from one MIDI port (a DJ
// mixer, CDJ, drum machine or DAW), followed by core/midi-clock.hpp. It
// opens the port itself, apart from the mixer's MIDI input. With Windows
// MIDI Services or on macOS the mixer can have the same port open too; with
// plain WinMM a port opens once, so a port used for clock can't also be a
// controller.
//
// Settings (tempo.json, "midi_clock"):
//   port   the input port's name; empty = off

#include "core/midi-clock.hpp"
#include "plugin/tempo/tempo-service.hpp"

#include <memory>
#include <mutex>
#include <string>
#include <vector>

class QObject;

namespace pm::midi {
class MidiInput;
}

namespace pm::tempo {

class MidiClockInput : public TempoInput {
public:
	MidiClockInput();
	~MidiClockInput() override;

	Source source() const override { return Source::MidiClock; }
	void start(obs_data_t *settings) override;
	void stop() override;
	std::string statusText() const override;
	QWidget *createSettingsWidget(obs_data_t *settings, QWidget *parent) override;

private:
	// Backend thread.
	void onRealtime(std::span<const uint8_t> bytes, int64_t steadyNs);
	// UI thread: opens the port if it is there, after start and hot-plug.
	void syncPort();
	std::vector<std::string> availablePorts() const;

	std::string port_;
	std::unique_ptr<midi::MidiInput> input_;
	// Queued port changes run in its thread (the UI's) and die with it.
	std::unique_ptr<QObject> context_;

	mutable std::mutex mutex_; // the tracker and the port state
	MidiClock clock_;
	std::string portState_; // "not connected", an open error, or empty when open
};

} // namespace pm::tempo
