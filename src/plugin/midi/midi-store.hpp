#pragma once

#include "core/midi.hpp"

#include <obs.h>

#include <string>
#include <vector>

namespace pm::midi {

// Serialization to obs_data (JSON). The MIDI config is saved per machine
// in the module config folder; profiles are standalone JSON files that can
// be shared. Callers own the returned references.
obs_data_t *configToData(const MidiConfig &config);
MidiConfig configFromData(obs_data_t *data);

obs_data_t *profileToData(const Profile &profile);
Profile profileFromData(obs_data_t *data);

const char *addressTypeName(AddressType type);
const char *controlKindName(ControlKind kind);
const char *buttonModeName(ButtonMode mode);

struct ImportResult {
	std::vector<Binding> bindings;
	std::vector<std::string> notes;   // what was skipped or changed, for the user
	std::vector<std::string> devices; // device names the bindings listened to
};

// Converts an obs-midi-mg config (obs-midi-mg-config.json, v3) into direct
// bindings: opacity and hue bindings on channel scenes (CH N / CH N FX) or
// on "N - " sources become channel bindings, and filter bindings on the
// mix scene become master filter bindings. Disabled bindings are skipped.
ImportResult importObsMidiMg(obs_data_t *mmgConfig, const std::string &mixScene);

} // namespace pm::midi
