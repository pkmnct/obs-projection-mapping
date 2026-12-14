# MIDI controllers reference

[Docs home](../README.md) · [MIDI controllers guide](../midi-controllers.md)

#
The mixer reads MIDI itself (through
[libremidi](https://github.com/celtera/libremidi): WinMM on Windows,
CoreMIDI on macOS, ALSA on Linux). Controls bind to mixer controls such as
"CH 3 opacity", "Blackout" or "Snapshot 2", never to OBS sources or filters
by name, so renaming or swapping sources never breaks a mapping.

- **Profiles** describe a controller: its controls (what each sends) and
  its **strips**, groups of controls with a role each (fader = opacity,
  knob = hue) that drive whichever channel the strip is linked to. Strip
  *n* drives CH *n* until relinked from the picker in a lane's header.
  **Banks** shift every strip by the bank size (the stepper in the dock's
  top bar), so six strips reach CH 7-12. On first start a built-in
  profile for a connected controller is picked; **Akai MPD24** and
  **Generic** ship with the plugin.
- **MIDI learn**: right-click any lane control, master control or snapshot
  button and choose **Learn MIDI...**, then move a control. A dot marks
  controls that MIDI drives; the tooltip says by what. **Forget MIDI**
  removes it. Learned mappings override a strip's role on the same control.
- **Soft takeover**: after a value changes from elsewhere (the dock, a
  snapshot, a bank switch) a fader or knob does nothing until it reaches
  that value. The lane shows "Pick up: fader at 40%" meanwhile.
- **MIDI...** (top bar) opens the settings: the profile and input ports
  (with activity lights), strips and bank size, the mapping table (button
  mode toggle / momentary / trigger, invert, pick up), import from
  obs-midi-mg, and a live monitor of every message and what it did.

Settings are per machine (`plugin_config/obs-projection-mapping/midi.json`),
since the controller belongs to the computer, and mappings name mixer
controls that every collection has. With Windows MIDI Services installed
(Windows 11) ports are shared, so obs-midi-mg and other apps can keep the
controller open too.

A profile is a JSON file; **Save profile...** writes the current one to
share, and **Load profile...** adds one:

```json
{
  "name": "My Controller",
  "port_match": "MyCtl",
  "bank_size": 8,
  "controls": [
    {"id": "F1", "label": "Fader 1", "type": "cc", "channel": 1, "number": 1, "kind": "absolute"},
    {"id": "E1", "label": "Encoder 1", "type": "cc", "channel": 1, "number": 16,
     "kind": "relative", "relative": "twos_complement"},
    {"id": "P1", "label": "Pad 1", "type": "note", "channel": 10, "number": 36, "kind": "button"}
  ],
  "strips": [
    {"name": "Strip 1", "controls": [{"control": "F1", "role": "opacity"}, {"control": "E1", "role": "hue"}]}
  ]
}
```

- `port_match`: ports whose name contains it (any case) are opened.
- `type`: `cc`, `note`, `pitch_bend` or `program`. `kind`: `absolute`
  (faders, knobs), `relative` (encoders: `twos_complement`,
  `binary_offset` or `sign_magnitude`) or `button`.
- Strip roles: `opacity`, `hue`, `mute`, `grid`, `grid_width`,
  `grid_height`, `distort`, `distort_amount`, `key`, `key_similarity`,
  `key_smoothness`, `key_spill`, `crossfade_ms`,
  `next_source`, `previous_source`, `cycle_fit`, `media_play_pause`,
  `media_restart`, `media_next`, `media_previous`, `select_lane`.

To find out what a controller sends, use the monitor, or run
`midi-probe` (built with the plugin; no OBS needed): with no arguments it
lists ports, and `midi-probe mpd24` prints every message from matching
ports.
