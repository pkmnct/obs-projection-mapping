#pragma once

#include "core/mixer.hpp"

#include <obs.h>

namespace pm {

// Serialization to obs_data so the mixer is saved inside the OBS scene
// collection. Callers own the returned reference.
obs_data_t *mixerToData(const MixerState &state);
MixerState mixerFromData(obs_data_t *data);

const char *fitModeName(FitMode fit);
FitMode fitModeFromName(const char *name);

} // namespace pm
