#pragma once

// The MilkDrop source (pm_milkdrop_source): MilkDrop presets rendered by
// projectM inside OBS, reacting to an OBS audio source or the output mix.
//
// Presets come from a folder (every .milk under it). They change on the
// beat clock's bars (pm_tempo_bar), every so many seconds, or by hand
// (Next/Previous in the properties); in order or shuffled. Presets that
// crash, hang or are rejected are blocked and skipped from then on (see
// preset-library.hpp); presets OpenDrop VJ's library scan found broken,
// black or frozen can be skipped too.

namespace pm::viz {

void registerMilkdropSource();
// OBS_FRONTEND_EVENT_EXIT: stops background preview rendering.
void shutdownMilkdrop();
// obs_module_unload: waits for renderers still stopping (their helpers).
void unloadMilkdrop();

} // namespace pm::viz
