# Clips reference

[Docs home](../README.md) · [Clips and codecs guide](../clips-and-codecs.md)


**Add Source > Clip** plays a video file in time with the plugin's tempo
clock (tap, MIDI clock, Ableton Link and the other tempo inputs). It is an
ordinary OBS media source, so it works in any scene and in VJ Mixer
channels, whose transport buttons drive it.

## Modes

- **Beat lock** (the default): every frame the clip shows the media time
  that puts its downbeat on the launch beat and on every loop after it.
  It follows tempo changes and nudges at once and never drifts, however
  long it runs.
- **Speed follow**: plays from where it is at the clock's tempo divided by
  the clip's (speed changes are eased in and never restart it). Phase can
  wander, as with the old mpv prototype; use it for clips without a clear
  loop.
- **Free**: plays at normal speed.

Beat lock and speed follow need the clip's BPM; without one the clip
plays free (the properties say so).

The clip plays as **Clip BPM x BPM multiplier**, so a clip whose visual
rhythm is 43.1 BPM with a multiplier of 3 plays as 129.3 BPM. **Loop
start** and **Loop end** (0 = the end of the file) set the loop; the
**Downbeat** is where beat 1 of a bar is, and every launch starts there.
**Beats per loop** (0 = auto) is the loop length at the clip's tempo,
rounded to whole beats. With **Loop** off the clip plays one pass and
holds its last frame.

## Launching

**Launch quantize** (off, next beat, next bar, every N beats) decides when
the clip starts: when it goes on air, on **Restart**, and on **Play**
after **Stop**. Until then it holds the downbeat frame. **Pause** freezes
the picture; in beat lock, playing again re-locks to the clock. **Next**
and **Previous** move one bar; seeking (the media slider) moves the lock's
phase.

Audio is not played: VJ clips are usually silent.

## Codecs and memory

Beat lock needs any frame at any moment. If the loop's decoded frames fit
the **Frame cache limit** (default 1024 MB per clip, and 4 GB for all
clips together), the whole loop is decoded once into memory, nearest the
playhead first, and kept while the source is shown. Larger loops stream:
the clip decodes half a second ahead of the playhead and keeps the first
half second of the loop and of the downbeat ready, so wrapping round and
relaunching do not wait. The status line in the properties says which.
Frames are freed when the source is no longer shown.

Rough sizes per decoded frame: 1080p 4:2:0 8-bit (H.264, MJPEG) 3 MB, so
10 seconds at 30 fps is 0.9 GB; 4:2:2 10-bit (ProRes 422, DNxHR HQX) 8 MB;
RGBA (HAP) 8 MB.

Best for beat lock are intra-only codecs, where every frame decodes on its
own, so streaming jumps anywhere at once:

- **HAP** (`-c:v hap`, needs an FFmpeg built with Snappy), the usual VJ
  codec; decoded on the CPU here
- **ProRes** (`-c:v prores_ks -profile:v 1`), **DNxHR**
  (`-c:v dnxhd -profile:v dnxhr_sq`) or **MJPEG** (`-c:v mjpeg -q:v 3`)

Long-GOP H.264 and HEVC work, best when the loop fits the cache. When
they stream, a jump (wrapping round past the pinned start, a relaunch, a
seek) decodes on from the keyframe before it, which can show the previous
frame for a moment; encode them with short keyframe intervals (`-g 15`).

## Sidecar files

If `<file>.vj.json` (for example `flower.mp4.vj.json`, or `flower.vj.json`)
sits next to the media, its values are the clip's defaults: anything set
in the properties wins, and clearing a field brings the sidecar's value
back. The fields are the old prototype's `video_mapping.json` ones:

```json
{
  "bpm": 43.1,
  "bpm_multiplier": 3.0,
  "loop_start": 0.0,
  "loop_end": 19.15,
  "downbeat_start": 3.997
}
```

`loop_beats` may be added too. **Save to sidecar** writes the current
values.

## Analysis

**Analyze** (in the properties) decodes the first two minutes of the clip
on a background thread, small, and fills in the fields:

- **Clip BPM** from the visual rhythm: how much each frame differs from
  the one before (brightness, hue and saturation histograms, edges,
  contrast), autocorrelated; the multiplier is set to bring it into 80-160
  BPM
- **Loop end**: the frame after which the clip carries on best from its
  start, matched over several frames; the whole clip if none is seamless
- **Downbeat**: the beat phase where the changes (flashes weighted up)
  line up, then the beat of the bar with the strongest accent

Check the result by eye: a clip without a clear visual pulse gives no or
a meaningless tempo. Run OBS with `--verbose` to log, for each clip, the
beat, the media time and the frame shown on every beat.
