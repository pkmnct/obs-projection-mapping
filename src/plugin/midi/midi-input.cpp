#include "plugin/midi/midi-input.hpp"

#include <libremidi/libremidi.hpp>

#include <algorithm>

namespace pm::midi {

namespace {

std::string portName(const libremidi::input_port &port)
{
	return !port.display_name.empty() ? port.display_name : port.port_name;
}

bool isRealtime(uint8_t status)
{
	return status == 0xF2 || status == 0xF8 || status == 0xFA || status == 0xFB || status == 0xFC;
}

} // namespace

MidiInput::MidiInput(MessageCallback onMessage, ChangeCallback onPortsChanged)
	: onMessage_(std::move(onMessage)),
	  onPortsChanged_(std::move(onPortsChanged))
{
	libremidi::observer_configuration conf;
	conf.track_hardware = true;
	conf.track_virtual = true; // loopMIDI, IAC, ALSA virtual ports
	conf.notify_in_constructor = false;
	conf.input_added = [this](const libremidi::input_port &) {
		if (onPortsChanged_) {
			onPortsChanged_();
		}
	};
	conf.input_removed = conf.input_added;
	observer_ = std::make_unique<libremidi::observer>(
		conf, libremidi::observer_configuration_for(libremidi::midi1::default_api()));
}

MidiInput::~MidiInput()
{
	// Close inputs (stopping their callbacks) before the observer goes.
	closeAll();
	observer_.reset();
}

void MidiInput::setRealtimeCallback(RealtimeCallback onRealtime)
{
	onRealtime_ = std::move(onRealtime);
}

std::vector<std::string> MidiInput::availablePorts() const
{
	std::vector<std::string> names;
	for (const libremidi::input_port &port : observer_->get_input_ports()) {
		names.push_back(portName(port));
	}
	return names;
}

void MidiInput::sync(const std::function<bool(const std::string &)> &wanted)
{
	const std::vector<libremidi::input_port> ports = observer_->get_input_ports();
	auto available = [&](const std::string &name) {
		return std::any_of(ports.begin(), ports.end(),
				   [&](const libremidi::input_port &p) { return portName(p) == name; });
	};

	// Close unwanted ports and ports that went away.
	for (auto it = open_.begin(); it != open_.end();) {
		if (!wanted(it->first) || !available(it->first)) {
			it = open_.erase(it);
		} else {
			++it;
		}
	}
	std::erase_if(errors_, [&](const auto &entry) { return !wanted(entry.first) || !available(entry.first); });

	for (const libremidi::input_port &port : ports) {
		const std::string name = portName(port);
		if (!wanted(name) || open_.count(name)) {
			continue;
		}
		libremidi::input_configuration conf;
		conf.on_message = [this, name](const libremidi::message &m) {
			const std::span<const uint8_t> bytes(m.bytes.data(), m.bytes.size());
			if (onRealtime_ && !bytes.empty() && isRealtime(bytes[0])) {
				onRealtime_(name, bytes, m.timestamp);
			} else if (auto message = parse(bytes)) {
				onMessage_(name, *message);
			}
		};
		if (onRealtime_) {
			// Timing messages are dropped by default. Stamped on arrival
			// with the steady clock, which callers can map to their own.
			conf.ignore_timing = false;
			conf.timestamps = libremidi::timestamp_mode::SystemMonotonic;
		}
		auto in = std::make_unique<libremidi::midi_in>(conf, libremidi::midi_in_configuration_for(*observer_));
		if (auto error = in->open_port(port, "VJ Mixer"); error != stdx::error{}) {
			errors_[name] = std::string(error.message().data(), error.message().size());
			continue;
		}
		errors_.erase(name);
		open_[name] = std::move(in);
	}
}

std::vector<PortStatus> MidiInput::status() const
{
	std::vector<PortStatus> result;
	for (const std::string &name : availablePorts()) {
		PortStatus s;
		s.name = name;
		s.open = open_.count(name) > 0;
		if (auto it = errors_.find(name); it != errors_.end()) {
			s.error = it->second;
		}
		result.push_back(std::move(s));
	}
	return result;
}

void MidiInput::closeAll()
{
	open_.clear();
	errors_.clear();
}

std::string MidiInput::backendName() const
{
	return std::string(libremidi::get_api_display_name(observer_->get_current_api()));
}

} // namespace pm::midi
