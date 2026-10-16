// Lists MIDI input ports and prints what each control sends, for writing
// controller profiles. Runs without OBS on any platform.
//
//   midi-probe            list ports
//   midi-probe <match>    open ports whose name contains <match> (case
//                         insensitive; "*" for all) and print messages
//                         until Enter is pressed

#include "plugin/midi/midi-input.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <iostream>
#include <mutex>
#include <string>

using namespace pm::midi;

static bool contains(std::string haystack, std::string needle)
{
	auto lower = [](std::string s) {
		std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
		return s;
	};
	return lower(std::move(haystack)).find(lower(std::move(needle))) != std::string::npos;
}

static const char *typeName(MessageType type)
{
	switch (type) {
	case MessageType::ControlChange:
		return "CC";
	case MessageType::NoteOn:
		return "Note on";
	case MessageType::NoteOff:
		return "Note off";
	case MessageType::PitchBend:
		return "Pitch bend";
	case MessageType::ProgramChange:
		return "Program";
	}
	return "?";
}

int main(int argc, char **argv)
{
	std::mutex printMutex;
	MidiInput input(
		[&](const std::string &port, const Message &m) {
			std::lock_guard lock(printMutex);
			std::printf("%-28s %-10s ch%-2d #%-3d = %d\n", port.c_str(), typeName(m.type), m.channel,
				    m.number, m.value);
			std::fflush(stdout);
		},
		[&] {
			std::lock_guard lock(printMutex);
			std::printf("(ports changed)\n");
		});

	std::printf("Backend: %s\n", input.backendName().c_str());
	const auto ports = input.availablePorts();
	std::printf("%zu input port(s):\n", ports.size());
	for (const std::string &name : ports) {
		std::printf("  %s\n", name.c_str());
	}
	if (argc < 2) {
		return 0;
	}

	const std::string match = argv[1];
	input.sync([&](const std::string &name) { return match == "*" || contains(name, match); });
	for (const PortStatus &s : input.status()) {
		if (s.open || !s.error.empty()) {
			std::printf("%s: %s\n", s.name.c_str(), s.open ? "open" : s.error.c_str());
		}
	}
	std::printf("Move controls; press Enter to quit.\n");
	std::string line;
	std::getline(std::cin, line);
	return 0;
}
