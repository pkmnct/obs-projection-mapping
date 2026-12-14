# Projection mapping

Send parts of the OBS picture to projectors and screens. You make your visuals as normal in OBS (including the VJ
Mixer); the plugin cuts the canvas into **slices** and shows each one fullscreen on its own display.

```
Canvas (the OBS picture)  ->  Output (one window on one display)  ->  Slice (part of the canvas)
```

## Set up your displays

1. Connect the projectors and screens and set them to **Extend** (not duplicate) in Windows/macOS display settings.
2. Open **Tools > Projection Mapping Editor**.
3. Click **Set up displays**. Every display except the one OBS is on gets an output.
4. Click **Identify**: each display flashes its name, so you know which box is which.
5. Drag each box to the part of the canvas that display should show. Drag a corner to resize (hold **Shift** to free the
   aspect, **Alt** to turn off snapping, arrow keys to nudge).
6. Optional: **Fit to boxes** sizes the OBS canvas to match the screens.
7. Tick **Outputs live**. **Test pattern** draws an alignment grid instead of the picture, handy for lining up projectors.

![The projection mapping editor](images/mapping-editor.svg)

## Staying safe on stage

The output windows cover the whole display and hide the mouse. **Ctrl+Shift+F12** always turns them off. They never default
to the display OBS is on, and are not switched on again at startup if one would cover OBS. In **Settings > Hotkeys**
(search "Projection Mapping") you can add keys for *Outputs live* and *Test pattern*.

## Tips

- Set **Settings > Video > Common FPS Values** to your displays' refresh rate (usually 60): at 30 FPS motion judders.
- The picture is drawn as SDR; keep the canvas in the normal colour space (not HDR).
- Video-wall controller or splitter: give one output several slices (details panel next to the arrangement view).
- Corner-pin (keystone) editing is not built yet; see the [roadmap](reference/roadmap.md).

All options: [Projection mapping reference](reference/projection-mapping.md).
