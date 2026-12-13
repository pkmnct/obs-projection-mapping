#pragma once

// "Beat Modulate": a video filter for any source that moves something on
// the beat. An LFO (core/tempo.hpp) running on the tempo clock sweeps a
// value between Low and High and applies it to:
//
//   Opacity, Brightness, Zoom   drawn by the filter itself
//   A setting                   any numeric setting of the source or of
//                               another filter on it (a hue, a shader
//                               parameter, a crop), written on each tick
//
// Several Beat Modulate filters can be stacked on one source.

namespace pm::tempo {

void registerBeatModulateFilter();

} // namespace pm::tempo
