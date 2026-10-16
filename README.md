# OBS Projection Mapping

An OBS Studio plugin that maps regions of the OBS canvas onto physical
displays and projectors. Compose content in ordinary OBS scenes; the plugin
renders slices of the program canvas into its own fullscreen output windows.

Windows only for now. Targets the latest OBS release (currently 32.2.2).

## Model

```
Surface (the OBS canvas)
 +- Output: one fullscreen window on one monitor
     +- Slice: input quad on the surface -> output quad in the window
```

- One CRT per monitor = one output with one slice.
- A 2x2 video-wall controller = one output with four slices.
- A **preview** output shows the whole surface with every slice outlined.
- Monitors are identified by their Windows connector device path, so outputs
  stay on the right display across reboots even when monitors share a name.
- The layout is saved inside the OBS scene collection.

Slices are full quads with a projective (homography) mapping in the shader,
so corner-pin keystone needs only an editor. The arrangement view moves
and resizes slices; corner-pin editing is not built yet.

## Layout

- `src/core/` - geometry and data models (mapping and VJ mixer), no OBS or
  Qt dependency (unit tested)
- `src/plugin/` - OBS module: dock, output windows, renderer, persistence
- `src/plugin/mixer/` - VJ Mixer: channel manager, dock, preview atlas
- `data/effects/projection.effect` - slice mapping shader
- `tools/` - one-off migration scripts
- `tests/` - core and serialization tests

## Building

Build OBS from source first (see the OBS wiki "Build Instructions For
Windows"), then install its SDK into the build tree:

```
cmake --install <obs>/build_x64 --config RelWithDebInfo --component Development --prefix <obs>/build_x64/sdk
```

With CMake 4.x the OBS dependency step can fail with "Can't restore time"
while extracting the Qt6 or CEF zips. Verify the zip against the hash in
the OBS `CMakePresets.json`, extract it with `tar -xmf <zip> -C <dest>`, and
write that hash to `.deps/.dependency_<name>_x64.sha256`.

Then build the plugin:

```
set OBS_SOURCE_DIR=D:\Repositories\obs-studio
cmake --preset windows-x64
cmake --build --preset windows-x64
ctest --test-dir build_x64 -C RelWithDebInfo
cmake --install build_x64 --config RelWithDebInfo --prefix %OBS_SOURCE_DIR%\build_x64\rundir\RelWithDebInfo
```

Run the development OBS with `obs64.exe --portable` from
`rundir\RelWithDebInfo\bin\64bit` to keep its config separate from an
installed OBS.

The core library builds without OBS: `cmake --preset core-only`.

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
Mix scene (default "Main Scene"; master effects stay on it)
 +- CH 1 .. CH n   nested scene items, CH 1 at the bottom; filter: Opacity
     +- CH n FX    filters: Color Correction, Grid, Distort; holds the source
VJ Library         holds every library source so none is destroyed
```

- **Channel effects** are filters on the channel scenes and stay put when
  the source changes. Their order is fixed: hue, grid, distort on `CH n FX`,
  and opacity alone on `CH n`, applied after everything else.
- **Source effects** (keys, crops) stay on the source and travel with it.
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

Do this in a portable development OBS first, never on the installed
config (see Building).

1. **Docks > VJ Mixer**, then **Set up from existing scene**. It backs up
   the scene collection file next to itself (as
   `<collection>.json.before-vj-mixer-<time>.bak`; rename it to `.json` to
   restore it), picks a starting source for
   each channel from `N - ` name prefixes (a source visible in the mix
   scene wins over hidden ones with the same prefix), moves every source in
   the mix scene into `VJ Library`, and replaces them with the channel
   scenes, stacked as before. Each seeded source's fader opacity and hue are
   carried over to its channel, and reset on every prefixed source. Run it
   with outputs off: the program may flicker for a frame.
   **Create empty channels** adds channels without moving anything.
2. Retarget obs-midi-mg with OBS closed:

   ```
   python tools/migrate-midi-to-channels.py <rundir>\config\obs-studio\plugin_config\obs-midi-mg\obs-midi-mg-config.json
   ```

   Faders move to `CH N` / `Opacity`, knobs to `CH N FX` /
   `Color Correction`. Bindings that become duplicates are disabled,
   bindings on the mix scene are untouched, and the config is backed up
   first. Add `--dry-run` to only see the diff. The script refuses any path
   under `%APPDATA%`.

### The dock

- **Lanes**, one per channel, in the mix scene's order: a pre-fader live
  preview, the source picker (or drag a library tile onto the lane),
  Fit / Fill / Stretch, media transport (play/pause, restart, previous,
  next; speed for media sources), the opacity fader and hue dial (both
  follow MIDI live), mute, grid on/off with tile counts, distort, blend
  mode, the crossfade time, and **Channel FX...** / **Source FX...** for
  the full filter dialogs.
- **Crossfade on swap**: with a crossfade time set, loading a source fades
  it in over the old one using scene item show/hide transitions.
- **Library**: live tiles of the sources and scenes you have added (setup
  adds the mix scene's sources). **+** creates a new source of any type or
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
- **Settings**: mix scene, shader paths, channel count (channels past 6
  have no hardware strip and are mouse only; lowering the count keeps the
  extra scenes and takes them off air), default crossfade, blackout time,
  preview rate.

Hotkeys (Settings > Hotkeys, unbound by default): **VJ Mixer: Blackout**
and **VJ Mixer: Recall snapshot 1-8**. The `Master` filter can also be
bound to a pad in obs-midi-mg.

Previews are rendered only while the dock is visible: one texture for all
of them, read back without stalling the GPU.

### Roadmap

1. Native MIDI with MIDI-learn on any dock control, relinkable strips and
   banks, soft takeover and LED feedback, retiring obs-midi-mg.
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

## License

GPL-3.0, see [LICENSE](LICENSE).
