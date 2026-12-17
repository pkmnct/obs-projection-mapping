#pragma once

// The Clip source ("Clip" in Add Source): plays a video file locked to the
// tempo clock (beat lock), following its tempo (speed follow) or freely,
// with launch quantize and OBS's media controls. Frames come from a
// FrameCache; the playhead is the core's (core/clip.hpp). An "Analyze"
// button finds the clip's tempo, loop and downbeat.
//
// Defaults come from a sidecar next to the media, if there is one:
// <media file>.vj.json (or <media name without extension>.vj.json) with the
// prototype's video_mapping.json fields:
//
//   {"bpm": 43.1, "bpm_multiplier": 3.0, "loop_start": 0.0,
//    "loop_end": 19.15, "downbeat_start": 3.997}

namespace pm::clip {

void registerSource();
// obs_module_unload: waits for clips' decoding threads to finish.
void shutdownSources();

} // namespace pm::clip
