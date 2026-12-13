# OBS Projection Mapping

An OBS Studio plugin that maps regions of the OBS canvas onto physical
displays and projectors. Compose content in ordinary OBS scenes; the plugin
renders slices of the program canvas into its own fullscreen output windows.

Runs on Windows and macOS. Targets the latest OBS release (currently 32.2.2).

## Install

Requires OBS Studio 32.2 or newer on 64-bit Windows 10 or 11, or macOS 13
or newer on Apple Silicon.

### Windows

1. Download `obs-projection-mapping-<version>-windows-x64.zip` from the
   [latest release](https://github.com/pkmnct/obs-projection-mapping/releases/latest).
   (The `-pdb.zip` next to it holds debug symbols; you don't need it.)
2. Close OBS.
3. Extract the zip into `C:\ProgramData\obs-studio\plugins\`, so you end up
   with `C:\ProgramData\obs-studio\plugins\obs-projection-mapping\bin\64bit\obs-projection-mapping.dll`.
   Windows will ask for administrator permission.
4. Start OBS. **Tools > Projection Mapping Editor** should now be there.

To update, close OBS and replace that folder with the new release. To
uninstall, delete it.

### macOS

1. Download `obs-projection-mapping-<version>-macos-arm64.zip` from the
   latest release and close OBS.
2. Unzip it into `~/Library/Application Support/obs-studio/plugins/`, so you
   end up with `.../plugins/obs-projection-mapping.plugin`.
3. The build is not notarized, so clear the download quarantine flag:
   `xattr -dr com.apple.quarantine ~/Library/Application\ Support/obs-studio/plugins/obs-projection-mapping.plugin`
4. Start OBS. **Tools > Projection Mapping Editor** should now be there.

Update or uninstall by replacing or deleting the `.plugin` folder.

Limits: the plugin finds OBS's libraries in `/Applications/OBS.app` (or, if
it is inside the app bundle, the bundle it is in), so OBS installed
anywhere else, such as `~/Applications` or a renamed beta copy, needs the
plugin placed inside that app's `Contents/PlugIns` instead. Only Apple
Silicon is built and supported; the build scripts accept Intel
(`--arch x86_64`), but it is untested and not released.

If the plugin doesn't appear, check **Help > Log Files > View Current Log**
for a line starting with `[projection-mapping]`.

## Model

```
Surface (the OBS canvas)
 +- Output: one fullscreen window on one monitor
     +- Slice: input quad on the surface -> output quad in the window
```

- One CRT per monitor = one output with one slice.
- A 2x2 video-wall controller = one output with four slices.
- A **preview** output shows the whole surface with every slice outlined.
- Monitors are identified by their connector device path (Windows) or display
  UUID (macOS), so outputs
  stay on the right display across reboots even when monitors share a name.
- The layout is saved inside the OBS scene collection.

Slices are full quads with a projective (homography) mapping in the shader,
so corner-pin keystone needs only an editor. The arrangement view moves
and resizes slices; corner-pin editing is not built yet.

## Usage

1. Open **Tools > Projection Mapping Editor** (or **Open editor** in the
   **Docks > Projection Mapping** control dock).
2. Click **Set up displays**. Every connected display except the one OBS is
   on gets an output, laid out on the canvas at its native size.
3. Click **Identify** to flash each output's name on its physical display.
4. In the arrangement view, drag each box to the part of the canvas that
   display should show. Drag corners to resize (aspect locked; hold Shift to
   free it), hold Alt to disable snapping, and nudge with the arrow keys.
   The canvas thumbnail behind the boxes is live.
5. Optionally size the canvas to the screens: **Fit to boxes** sets the OBS
   base resolution to wrap the arranged boxes with every display at native
   resolution (e.g. three 1024x768 CRTs in an L become 2048x1536), or type a
   size and click **Apply**. Existing scene sources are not moved or scaled.
6. Tick **Outputs live**. **Test pattern** draws an alignment grid instead
   of content.

Precise values, extra slices (for video-wall splitters) and a fullscreen
**preview** output are in the details panel beside the arrangement view. The control dock
keeps **Outputs live**, **Test pattern** and **Identify** at hand during a show.

### Safety

Output windows are borderless, always on top and hide the cursor. To get
out of them at any time, use the "Projection Mapping: Turn outputs off"
hotkey (default **Ctrl+Shift+F12**; rebind it, or bind "Toggle outputs
live" and "Toggle test pattern", in **Settings > Hotkeys**). Projection
outputs never default to the monitor OBS is on, choosing it asks for
confirmation, and outputs are not turned back on at startup while one would
cover OBS.

### Frame rate

OBS draws the outputs once per canvas frame. Set **Settings > Video >
Common FPS Values** to match the displays' refresh rate (usually 60);
at 30 FPS motion judders on 60 Hz displays and projectors.

### HDR

Outputs are drawn as SDR. With an HDR canvas color space (Rec. 2100 PQ or
HLG) highlights clip; the plugin logs a warning when going live.

## VJ Mixer

A second dock, **VJ Mixer**, mixes visuals on stable **channels** instead
of binding hardware to individual sources. Load any source into a channel
from a library and the faders and knobs keep working, with no MIDI remap.

### Model

```
Mix scene (default "VJ Mix"; master effects stay on it)
 +- CH 1 .. CH n   nested scene items, CH 1 at the bottom; filter: Opacity
     +- CH n FX    filters: Chroma Key, Color Correction, Grid, Distort;
                   holds the source
VJ Library         holds every library source so none is destroyed
```

- **Channel effects** are filters on the channel scenes and stay put when
  the source changes. Their order is fixed: key, hue, grid, distort on
  `CH n FX`, and opacity alone on `CH n`, applied after everything else.
  The key comes first so it keys the source's own colours, before the hue
  shift changes them; it is off until turned on.
- **Source effects** (crops, or a key that belongs to one clip) stay on the
  source and travel with it.
- Opacity sits on its own scene so lane previews can show each channel
  *pre-fader*: they render `CH n FX`. Rendering a filter directly does not
  work, because outside the main render libobs re-runs the parent's whole
  filter chain, opacity included.
- Sources are referenced by UUID, so renaming them breaks nothing. Each
  source's placement is remembered when it leaves a channel, stored in
  libobs's own canvas-relative units, so it survives profile switches
  between canvas sizes. Fit, Fill and Stretch are re-applied when the
  canvas changes.
- The channel scenes are ordinary scenes: the collection still opens
  without the plugin, and MIDI and obs-websocket can target them by name.
- Grid and distort use obs-shaderfilter and two shader files (paths in the
  mixer settings). Without them the mixer still works; those controls are
  greyed out.

### Setting up

1. **Docks > VJ Mixer**, then **Set up...**. It adds the mix scene
   (default `VJ Mix`) with empty channels and a `VJ Library` scene. It
   never switches the program, which may be going out to a projector; in
   studio mode the mix scene goes to the preview. Switch to it when ready.
   If the mix scene already is the program scene, its new channels are
   empty, so the output does not change.
   Nothing already in the collection is changed or removed. Setup stops if
   `VJ Library`, `CH n` or `CH n FX` already exist, or if the mix scene
   exists and has sources in it: rename them, choose another mix scene in
   Settings, or set up in a new scene collection. The mix scene cannot be
   named like one of the mixer's own scenes.

   The default mix scene changed from `Main Scene` to `VJ Mix`. Collections
   already set up keep the name they saved; one not set up yet keeps
   `Main Scene` only while that scene is empty or missing.
2. Connect a controller (see MIDI controllers below). Coming from
   obs-midi-mg, open **MIDI... > Mappings > Import from obs-midi-mg...**,
   then disable those bindings in obs-midi-mg so nothing acts twice.

### Docks and layout

The mixer is three docks, so each can be placed, tabbed or floated on its
own: **VJ Mixer** (snapshots, lanes, MIDI), **VJ Library** (the source
tiles) and **VJ Master** (master fader and blackout). **Reset layout** in
the VJ Mixer dock, or **Tools > Dock Layouts > Reset VJ Layout**, puts them
in a default arrangement and leaves OBS's own docks alone; **Restore
Previous Layout** undoes it, back to the layout from before the first reset
since the last restore or saved layout applied. Setup does the same if you tick "Arrange the
plugin's docks"; otherwise it just opens VJ Library and VJ Master next to
VJ Mixer. **Save Current Layout...** keeps a named arrangement to
switch back to later.

Upgrading from a build where the library and master were inside VJ Mixer:
on the first start, if VJ Mixer is open, VJ Library and VJ Master open next
to it. Otherwise find them under **Docks**.

### The dock

- **Lanes**, one per channel, in the mix scene's order: a pre-fader live
  preview, the source picker (or drag a library tile onto the lane),
  **Reset** (clear the source's transform and crop and size it to the full
  output) and Fit / Fill / Stretch, media transport (play/pause, restart, previous,
  next; speed for media sources), the opacity fader and hue dial (both
  follow MIDI live), mute, grid on/off with tile counts, distort, the
  chroma key, blend mode, the crossfade time, and **Channel FX...** /
  **Source FX...** for the full filter dialogs.
- **Chroma key**: **Key** turns it on; the swatch picks green, blue,
  magenta or a custom colour, and **Pick** takes the colour from the
  preview: the lane shows the loaded source unkeyed (the program is not
  affected) until you click the colour to key out (right-click cancels).
  While the key is on, similarity, smoothness and spill reduction sliders
  show under it. Snapshots save the key with the other channel effects.
- **Crossfade on swap**: with a crossfade time set, loading a source fades
  it in over the old one using scene item show/hide transitions.
- **Library** (its own dock): live tiles of the sources and scenes you have added. **+** creates a new source of any type or
  adds an existing source or scene; the trash can removes the selected one
  (a source used in no other scene is deleted, after asking; one loaded in a
  channel must be unloaded first); the gear and filter buttons open its
  properties and filters. Right-click a tile to load it into a channel or
  rename it. Drag a tile onto a lane, or select a lane and double-click the
  tile. A badge shows the channels a source is loaded in. Turn off **Live
  library previews** to save GPU; tiles then refresh about once a second.
- **Master**: a master fader (the `Master` filter, always last on the mix
  scene) and **Blackout**, which fades to black over the blackout time
  (0 = cut) and back again. Each other filter on the mix scene gets an
  on/off toggle and its main parameter.
- **Snapshots**: save every channel's source, effects and blend mode;
  click to recall them all at once (with crossfades), right-click to save
  over, rename or delete. Opacity and mute are left out unless enabled in
  the settings, so a recall never fights the physical faders.
- **Settings**: mix scene, shader paths, channel count (raising it stops
  if the new `CH n` or `CH n FX` scenes already exist; lowering it keeps
  the extra scenes and takes them off air), how new and reset sources fill
  the output (stretch, fill or fit; sources added to the library start this
  way), default crossfade, blackout time, preview rate.

Hotkeys (Settings > Hotkeys, unbound by default): **VJ Mixer: Blackout**
and **VJ Mixer: Recall snapshot 1-8**.

Previews are rendered only while the dock is visible: one texture for all
of them, read back without stalling the GPU.

### MIDI controllers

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

### Roadmap

1. MIDI feedback: LEDs and motor faders following the mixer, and pad lights
   for loaded channels and the active snapshot.
2. Built-in effect filters (grid, VHS, mirror, kaleidoscope, feedback)
   instead of external shader files.
3. An Arena-style clip grid per channel, decks, per-clip presets and media
   cue points.
4. Tempo (tap, Ableton Link, MIDI clock) and modulators (LFOs, audio and
   beat envelopes) for any parameter, tempo-synced crossfades and autopilot.
5. An A/B crossfader.
6. Solo and a cue output: any lane's pre-fader preview on the console
   display through projection mapping.
7. Native OSC. obs-websocket already works, since channels are ordinary
   scenes and filters.
8. Routing channels to projection-mapping slices and outputs.

## Clips

**Add Source > Clip** plays a video file in time with the plugin's tempo
clock (tap, MIDI clock, Ableton Link and the other tempo inputs). It is an
ordinary OBS media source, so it works in any scene and in VJ Mixer
channels, whose transport buttons drive it.

### Modes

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

### Launching

**Launch quantize** (off, next beat, next bar, every N beats) decides when
the clip starts: when it goes on air, on **Restart**, and on **Play**
after **Stop**. Until then it holds the downbeat frame. **Pause** freezes
the picture; in beat lock, playing again re-locks to the clock. **Next**
and **Previous** move one bar; seeking (the media slider) moves the lock's
phase.

Audio is not played: VJ clips are usually silent.

### Codecs and memory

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

### Sidecar files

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

### Analysis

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

## Building from source

See [CONTRIBUTING.md](CONTRIBUTING.md).

## License

GPL-3.0, see [LICENSE](LICENSE).
