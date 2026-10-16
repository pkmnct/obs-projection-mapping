#pragma once

#include "core/midi.hpp"

#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace libremidi {
class midi_in;
class observer;
} // namespace libremidi

namespace pm::midi {

struct PortStatus {
	std::string name;
	bool open = false;
	std::string error; // why it could not be opened, e.g. in use elsewhere
};

// MIDI input ports through libremidi with the platform's default backend.
// Ports are identified by name, so a controller is found again after it is
// unplugged and replugged. No OBS or Qt.
//
// Threading: messages arrive on a backend thread (a WinMM callback, the
// CoreMIDI run loop, the ALSA poll thread) and port changes on the
// observer's; both callbacks must be thread-safe. Every other method is
// called from one owning thread.
class MidiInput {
public:
	using MessageCallback = std::function<void(const std::string &port, const Message &message)>;
	using ChangeCallback = std::function<void()>;

	MidiInput(MessageCallback onMessage, ChangeCallback onPortsChanged);
	~MidiInput();

	MidiInput(const MidiInput &) = delete;
	MidiInput &operator=(const MidiInput &) = delete;

	// Input port names available now.
	std::vector<std::string> availablePorts() const;

	// Opens the wanted ports that are available and not open, and closes
	// the rest (including ports that disappeared). Call again after a
	// port change notification.
	void sync(const std::function<bool(const std::string &)> &wanted);

	std::vector<PortStatus> status() const;
	void closeAll();

	// The backend in use, e.g. "Windows MultiMedia" or "CoreMIDI".
	std::string backendName() const;

private:
	MessageCallback onMessage_;
	ChangeCallback onPortsChanged_;
	std::unique_ptr<libremidi::observer> observer_;
	std::map<std::string, std::unique_ptr<libremidi::midi_in>> open_;
	std::map<std::string, std::string> errors_;
};

} // namespace pm::midi
