# Modulation on mixer controls: design

Status: not built. Audio and beat modulators exist as the Beat / Audio
Modulate filter (`src/plugin/tempo/beat-modulate-filter.cpp`). Putting one
on a channel's FX scene already works from OBS's filter dialog (target "a
setting", owner "Color Correction", setting "hue_shift"). What is missing is
doing it from the mixer, and it does not fit cleanly yet, for one reason.

## The problem: two writers per setting

The mixer treats the OBS filter settings as the truth: a knob or fader moves
the setting, MIDI moves it, and `ChannelManager` reads the live value back to
draw the dock (`controlsChanged`). A modulation filter that also writes
`hue_shift` every frame fights the knob: the dock would show the modulated
value, a MIDI knob would jump to wherever the modulator is, and snapshots
would store a moment of the wobble.

## Design: modulation is an offset on top of the knob

1. **Base and offset.** Each modulatable control keeps its knob value as the
   *base*. A modulator adds `(value - 0.5) * 2 * depth` (bipolar) or
   `value * depth` (unipolar) in the control's own range, clamped to it. The
   OBS setting then holds base + offset; the base lives in the mixer store
   (`mixer-store`, per channel, per control), not in the filter.
2. **Where it runs.** A `ModulationSlot` list per channel in `ChannelManager`,
   each `{control, mode (beat/audio), band settings, depth}`, driven from the
   existing tick. Audio slots acquire an `audio::Feed` (shared with every
   other consumer) and use `audio::AudioModulator` + `audio::Shaper`, the same
   core the filter uses, so the settings and behaviour match.
3. **Writers.** Only the slot writes the OBS setting. A knob or MIDI move
   changes the base (the mixer already knows when the move is its own, via
   `updateFilter`); live values read back for the dock are the base, not the
   OBS setting, while a slot is active.
4. **Snapshots** store bases and slot settings, so recalls restore the same
   modulation. Disabling a slot writes the base back.
5. **UI.** A small "~" button beside each knob/fader opens a popup: source
   (Beat / Audio), band, follow, gain, gate, depth, curve, smoothing; the knob
   draws a ring showing the live offset. Same labels as the filter.
6. **Migration.** A filter already doing this on the FX scene keeps
   working; the dock shows a "modulated by filter" marker and leaves the
   knob alone.

## Why not now

It needs the base/offset split through `ChannelManager`, the store, the
snapshots and MIDI feedback (roadmap item 1 would show the base on motor
faders), which is a change across the 5,000 lines of mixer code and should
land with feedback in view rather than bolted on beside it.
