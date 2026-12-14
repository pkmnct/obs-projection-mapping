# VJ Mixer reference

[Docs home](../README.md) · [Your first show](../first-show.md)

Everything the VJ Mixer does, in detail. If you are new, start with [Your first show](../first-show.md).

A second dock, **VJ Mixer**, mixes visuals on stable **channels** instead
of binding hardware to individual sources. Load any source into a channel
from a library and the faders and knobs keep working, with no MIDI remap.

## Model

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

## Setting up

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

## Docks and layout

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

## The dock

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
