#include "plugin/midi/midi-store.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <regex>

namespace pm::midi {

namespace {

constexpr int kFormatVersion = 1;

std::string getString(obs_data_t *data, const char *key)
{
	const char *value = obs_data_get_string(data, key);
	return value ? value : "";
}

template<typename T, typename F> void setArray(obs_data_t *data, const char *key, const std::vector<T> &items, F write)
{
	obs_data_array_t *array = obs_data_array_create();
	for (const T &item : items) {
		obs_data_t *d = obs_data_create();
		write(d, item);
		obs_data_array_push_back(array, d);
		obs_data_release(d);
	}
	obs_data_set_array(data, key, array);
	obs_data_array_release(array);
}

template<typename F> void forEachItem(obs_data_t *data, const char *key, F read)
{
	obs_data_array_t *array = obs_data_get_array(data, key);
	const size_t count = obs_data_array_count(array);
	for (size_t i = 0; i < count; ++i) {
		obs_data_t *d = obs_data_array_item(array, i);
		read(d);
		obs_data_release(d);
	}
	obs_data_array_release(array);
}

AddressType addressTypeFromName(const std::string &name)
{
	if (name == "note") {
		return AddressType::Note;
	}
	if (name == "pitch_bend") {
		return AddressType::PitchBend;
	}
	if (name == "program") {
		return AddressType::ProgramChange;
	}
	return AddressType::ControlChange;
}

ControlKind controlKindFromName(const std::string &name)
{
	if (name == "relative") {
		return ControlKind::Relative;
	}
	if (name == "button") {
		return ControlKind::Button;
	}
	return ControlKind::Absolute;
}

const char *relativeModeName(RelativeMode mode)
{
	switch (mode) {
	case RelativeMode::TwosComplement:
		return "twos_complement";
	case RelativeMode::BinaryOffset:
		return "binary_offset";
	case RelativeMode::SignMagnitude:
		return "sign_magnitude";
	}
	return "twos_complement";
}

RelativeMode relativeModeFromName(const std::string &name)
{
	if (name == "binary_offset") {
		return RelativeMode::BinaryOffset;
	}
	if (name == "sign_magnitude") {
		return RelativeMode::SignMagnitude;
	}
	return RelativeMode::TwosComplement;
}

ButtonMode buttonModeFromName(const std::string &name)
{
	if (name == "momentary") {
		return ButtonMode::Momentary;
	}
	if (name == "trigger") {
		return ButtonMode::Trigger;
	}
	return ButtonMode::Toggle;
}

// Address fields, shared by controls and bindings.
void addressToData(obs_data_t *d, const Address &a)
{
	obs_data_set_string(d, "type", addressTypeName(a.type));
	obs_data_set_int(d, "channel", a.channel);
	obs_data_set_int(d, "number", a.number);
}

Address addressFromData(obs_data_t *d)
{
	obs_data_set_default_int(d, "channel", 1);
	Address a;
	a.type = addressTypeFromName(getString(d, "type"));
	a.channel = std::clamp((int)obs_data_get_int(d, "channel"), 1, 16);
	a.number = std::clamp((int)obs_data_get_int(d, "number"), 0, 127);
	return a;
}

void bindingToData(obs_data_t *d, const Binding &b)
{
	addressToData(d, b.address);
	obs_data_set_string(d, "kind", controlKindName(b.kind));
	obs_data_set_string(d, "relative", relativeModeName(b.relative));

	obs_data_t *target = obs_data_create();
	obs_data_set_string(target, "param", paramInfo(b.target.param).key);
	if (b.target.channel > 0) {
		obs_data_set_int(target, "channel", b.target.channel);
	}
	if (!b.target.name.empty()) {
		obs_data_set_string(target, "name", b.target.name.c_str());
	}
	if (b.target.index > 0) {
		obs_data_set_int(target, "index", b.target.index);
	}
	obs_data_set_obj(d, "target", target);
	obs_data_release(target);

	obs_data_set_bool(d, "invert", b.response.invert);
	if (b.response.minimum) {
		obs_data_set_double(d, "min", *b.response.minimum);
	}
	if (b.response.maximum) {
		obs_data_set_double(d, "max", *b.response.maximum);
	}
	obs_data_set_string(d, "button_mode", buttonModeName(b.response.buttonMode));
	obs_data_set_double(d, "step", b.response.step);
	obs_data_set_bool(d, "soft_takeover", b.response.softTakeover);
}

std::optional<Binding> bindingFromData(obs_data_t *d)
{
	obs_data_t *target = obs_data_get_obj(d, "target");
	const auto param = target ? paramFromKey(getString(target, "param")) : std::nullopt;
	if (!param) {
		obs_data_release(target);
		return std::nullopt; // an unknown target (newer version): skip it
	}
	Binding b;
	b.address = addressFromData(d);
	b.kind = controlKindFromName(getString(d, "kind"));
	b.relative = relativeModeFromName(getString(d, "relative"));
	b.target.param = *param;
	b.target.channel = std::max(0, (int)obs_data_get_int(target, "channel"));
	b.target.name = getString(target, "name");
	b.target.index = std::max(0, (int)obs_data_get_int(target, "index"));
	obs_data_release(target);

	obs_data_set_default_double(d, "step", b.response.step);
	obs_data_set_default_bool(d, "soft_takeover", true);
	b.response.invert = obs_data_get_bool(d, "invert");
	if (obs_data_has_user_value(d, "min")) {
		b.response.minimum = obs_data_get_double(d, "min");
	}
	if (obs_data_has_user_value(d, "max")) {
		b.response.maximum = obs_data_get_double(d, "max");
	}
	b.response.buttonMode = buttonModeFromName(getString(d, "button_mode"));
	b.response.step = std::clamp(obs_data_get_double(d, "step"), 0.0001, 1.0);
	b.response.softTakeover = obs_data_get_bool(d, "soft_takeover");
	return b;
}

} // namespace

const char *addressTypeName(AddressType type)
{
	switch (type) {
	case AddressType::ControlChange:
		return "cc";
	case AddressType::Note:
		return "note";
	case AddressType::PitchBend:
		return "pitch_bend";
	case AddressType::ProgramChange:
		return "program";
	}
	return "cc";
}

const char *controlKindName(ControlKind kind)
{
	switch (kind) {
	case ControlKind::Absolute:
		return "absolute";
	case ControlKind::Relative:
		return "relative";
	case ControlKind::Button:
		return "button";
	}
	return "absolute";
}

const char *buttonModeName(ButtonMode mode)
{
	switch (mode) {
	case ButtonMode::Toggle:
		return "toggle";
	case ButtonMode::Momentary:
		return "momentary";
	case ButtonMode::Trigger:
		return "trigger";
	}
	return "toggle";
}

obs_data_t *profileToData(const Profile &profile)
{
	obs_data_t *data = obs_data_create();
	obs_data_set_int(data, "version", kFormatVersion);
	obs_data_set_string(data, "name", profile.name.c_str());
	obs_data_set_string(data, "port_match", profile.portMatch.c_str());
	obs_data_set_int(data, "bank_size", profile.bankSize);
	setArray(data, "controls", profile.controls, [](obs_data_t *d, const Control &c) {
		obs_data_set_string(d, "id", c.id.c_str());
		obs_data_set_string(d, "label", c.label.c_str());
		addressToData(d, c.address);
		obs_data_set_string(d, "kind", controlKindName(c.kind));
		if (c.kind == ControlKind::Relative) {
			obs_data_set_string(d, "relative", relativeModeName(c.relative));
		}
	});
	setArray(data, "strips", profile.strips, [](obs_data_t *d, const Strip &s) {
		obs_data_set_string(d, "name", s.name.c_str());
		setArray(d, "controls", s.controls, [](obs_data_t *cd, const StripControl &sc) {
			obs_data_set_string(cd, "control", sc.control.c_str());
			obs_data_set_string(cd, "role", paramInfo(sc.role).key);
		});
	});
	return data;
}

Profile profileFromData(obs_data_t *data)
{
	Profile profile;
	if (!data) {
		return profile;
	}
	obs_data_set_default_string(data, "name", profile.name.c_str());
	profile.name = getString(data, "name");
	profile.portMatch = getString(data, "port_match");
	profile.bankSize = std::clamp((int)obs_data_get_int(data, "bank_size"), 0, 32);
	forEachItem(data, "controls", [&](obs_data_t *d) {
		Control c;
		c.id = getString(d, "id");
		if (c.id.empty() || profile.find(c.id)) {
			return; // controls are referenced by id, which must be unique
		}
		c.label = getString(d, "label");
		if (c.label.empty()) {
			c.label = c.id;
		}
		c.address = addressFromData(d);
		c.kind = controlKindFromName(getString(d, "kind"));
		c.relative = relativeModeFromName(getString(d, "relative"));
		profile.controls.push_back(std::move(c));
	});
	forEachItem(data, "strips", [&](obs_data_t *d) {
		Strip s;
		s.name = getString(d, "name");
		forEachItem(d, "controls", [&](obs_data_t *cd) {
			const auto role = paramFromKey(getString(cd, "role"));
			const std::string control = getString(cd, "control");
			// Roles are per-channel targets on a known control.
			if (role && paramInfo(*role).perChannel && profile.find(control)) {
				s.controls.push_back({control, *role});
			}
		});
		if (s.name.empty()) {
			s.name = "Strip " + std::to_string(profile.strips.size() + 1);
		}
		profile.strips.push_back(std::move(s));
	});
	return profile;
}

obs_data_t *configToData(const MidiConfig &config)
{
	obs_data_t *data = obs_data_create();
	obs_data_set_int(data, "version", kFormatVersion);
	obs_data_t *profile = profileToData(config.profile);
	obs_data_set_obj(data, "profile", profile);
	obs_data_release(profile);
	setArray(data, "ports", config.ports,
		 [](obs_data_t *d, const std::string &name) { obs_data_set_string(d, "name", name.c_str()); });
	setArray(data, "strip_links", config.stripLinks,
		 [](obs_data_t *d, int channel) { obs_data_set_int(d, "channel", channel); });
	obs_data_set_int(data, "bank", config.bank);
	setArray(data, "bindings", config.bindings, bindingToData);
	return data;
}

MidiConfig configFromData(obs_data_t *data)
{
	MidiConfig config;
	if (!data) {
		return config;
	}
	if (obs_data_get_int(data, "version") > kFormatVersion) {
		blog(LOG_WARNING, "[vj-mixer] MIDI settings were saved by a newer version; unknown settings are dropped");
	}
	obs_data_t *profile = obs_data_get_obj(data, "profile");
	config.profile = profileFromData(profile);
	obs_data_release(profile);
	forEachItem(data, "ports", [&](obs_data_t *d) {
		const std::string name = getString(d, "name");
		if (!name.empty()) {
			config.ports.push_back(name);
		}
	});
	forEachItem(data, "strip_links", [&](obs_data_t *d) {
		config.stripLinks.push_back(std::clamp((int)obs_data_get_int(d, "channel"), 0, 32));
	});
	config.bank = std::clamp((int)obs_data_get_int(data, "bank"), 0, 31);
	forEachItem(data, "bindings", [&](obs_data_t *d) {
		if (auto b = bindingFromData(d)) {
			config.bindings.push_back(std::move(*b));
		}
	});
	return config;
}

// --- obs-midi-mg import --------------------------------------------------------

namespace {

// obs-midi-mg v3 constants, from its saved files.
constexpr long long kFilterCategory = 11;
constexpr long long kCustomSettings = 4;
constexpr long long kMidiDriven = 2;

bool fieldDriven(obs_data_t *fields, const char *key)
{
	obs_data_t *field = obs_data_get_obj(fields, key);
	const bool driven = field && obs_data_get_int(field, "state") == kMidiDriven;
	obs_data_release(field);
	return driven;
}

std::optional<Address> mmgAddress(obs_data_t *message)
{
	obs_data_t *type = obs_data_get_obj(message, "type");
	const std::string name = type ? getString(type, "string") : "";
	obs_data_release(type);
	Address a;
	if (name == "Control Change") {
		a.type = AddressType::ControlChange;
	} else if (name == "Note On" || name == "Note Off") {
		a.type = AddressType::Note;
	} else if (name == "Pitch Bend") {
		a.type = AddressType::PitchBend;
	} else if (name == "Program Change") {
		a.type = AddressType::ProgramChange;
	} else {
		return std::nullopt;
	}
	auto number = [&](const char *key) {
		obs_data_t *field = obs_data_get_obj(message, key);
		const int value = field ? (int)obs_data_get_int(field, "number") : 0;
		obs_data_release(field);
		return value;
	};
	a.channel = std::clamp(number("channel"), 1, 16);
	a.number = a.type == AddressType::PitchBend ? 0 : std::clamp(number("note"), 0, 127);
	return a;
}

} // namespace

ImportResult importObsMidiMg(obs_data_t *mmgConfig, const std::string &mixScene)
{
	ImportResult result;
	if (!mmgConfig) {
		result.notes.push_back("The file is not an obs-midi-mg configuration.");
		return result;
	}
	static const std::regex channelScene(R"(^CH (\d{1,2})( FX)?$)");
	static const std::regex prefixed(R"(^(\d{1,2}) - )");

	forEachItem(mmgConfig, "collections", [&](obs_data_t *collection) {
		const std::string collectionName = getString(collection, "name");
		forEachItem(collection, "bindings", [&](obs_data_t *binding) {
			const std::string label = collectionName + " / " + getString(binding, "name");
			obs_data_set_default_bool(binding, "enabled", true);
			if (!obs_data_get_bool(binding, "enabled")) {
				result.notes.push_back(label + ": disabled in obs-midi-mg, not imported");
				return;
			}

			std::vector<Address> addresses;
			forEachItem(binding, "messages", [&](obs_data_t *message) {
				if (auto a = mmgAddress(message)) {
					addresses.push_back(*a);
					const std::string device = getString(message, "device");
					if (!device.empty() && std::find(result.devices.begin(), result.devices.end(),
									 device) == result.devices.end()) {
						result.devices.push_back(device);
					}
				}
			});
			if (addresses.empty()) {
				result.notes.push_back(label + ": no MIDI message the mixer understands, not imported");
				return;
			}

			std::vector<Target> targets;
			forEachItem(binding, "actions", [&](obs_data_t *action) {
				const std::string source = getString(action, "source");
				const std::string filter = getString(action, "filter");
				obs_data_t *fields = obs_data_get_obj(action, "json");
				const bool filterSettings = obs_data_get_int(action, "category") == kFilterCategory &&
							    obs_data_get_int(action, "sub") == kCustomSettings;
				std::smatch match;
				if (!filterSettings) {
					result.notes.push_back(label + ": not a filter-settings action, not imported");
				} else if (std::regex_match(source, match, channelScene) ||
					   std::regex_search(source, match, prefixed)) {
					const int channel = std::stoi(match[1].str());
					if (fieldDriven(fields, "hue_shift")) {
						targets.push_back({Param::Hue, channel});
					} else if (fieldDriven(fields, "opacity")) {
						targets.push_back({Param::Opacity, channel});
					} else {
						result.notes.push_back(label + ": drives neither hue nor opacity, not imported");
					}
				} else if (source == mixScene && !filter.empty()) {
					targets.push_back({Param::MasterFilterValue, 0, filter});
				} else {
					result.notes.push_back(label + ": targets \"" + source +
							       "\", which is not a channel or the mix scene; not imported");
				}
				obs_data_release(fields);
			});

			for (const Target &target : targets) {
				for (const Address &address : addresses) {
					const bool taken = std::any_of(result.bindings.begin(), result.bindings.end(),
								       [&](const Binding &b) { return b.address == address; });
					if (taken) {
						result.notes.push_back(label + ": " + describe(address) +
								       " is already bound; this duplicate is skipped");
						continue;
					}
					Binding b;
					b.address = address;
					b.kind = address.type == AddressType::Note ? ControlKind::Button
										    : ControlKind::Absolute;
					b.target = target;
					result.bindings.push_back(b);
				}
			}
		});
	});
	return result;
}

} // namespace pm::midi
