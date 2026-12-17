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
// The modulator is either that LFO or a band of audio (Driven by): lows,
// mids, highs, everything or a custom range of an OBS audio source or the
// master mix, followed as a level or as peaks, with attack, release, gain
// and a gate (core/audio-analysis.hpp, plugin/audio/audio-feed.hpp). Amount,
// curve and smoothing shape either. Filters saved before audio existed
// have no "mod_source" and keep driving from the beat, unshaped.
//
// Several of these filters can be stacked on one source.

namespace pm::tempo {

void registerBeatModulateFilter();

} // namespace pm::tempo
