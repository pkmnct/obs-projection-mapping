# OBS Projection Mapping

An OBS Studio plugin that maps regions of the OBS canvas onto physical
displays and projectors. Compose content in ordinary OBS scenes; the plugin
renders slices of the program canvas into its own fullscreen output windows.

Windows only for now. Targets the latest OBS release (currently 32.2.2).

## Install

Requires OBS Studio 32.2 or newer on 64-bit Windows 10 or 11.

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
- Monitors are identified by their Windows connector device path, so outputs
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

## Building from source

See [CONTRIBUTING.md](CONTRIBUTING.md).

## License

GPL-3.0, see [LICENSE](LICENSE).
