#pragma once

#include "core/layout.hpp"

#include <obs.h>

namespace pm {

// Serialization to obs_data so the layout is saved inside the OBS scene
// collection. Callers own the returned reference.
obs_data_t *layoutToData(const Layout &layout);
Layout layoutFromData(obs_data_t *data);

} // namespace pm
