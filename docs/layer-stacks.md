# Blend modes and layer stacks

Two parts: how the VJ Mixer's blend modes are drawn (built), and how a
channel can hold a stack of layers (design, not built).

## 1. Blend architecture (built)

### The problem

OBS blends scene items with fixed-function GPU blending: normal, add,
subtract, screen, multiply, lighten, darken. Overlay, soft/hard light,
difference, exclusion, dodge/burn, the HSL modes and luma keys read the
backdrop in the pixel shader, so something has to give the shader the mix
of everything below the layer as a texture.

### Options weighed

| | Filter per channel ("blend" on `CH n`) | Custom mix source | **Filter on the mix scene (chosen)** |
|---|---|---|---|
| Backdrop | A filter sees only its own source. It would have to re-render `CH 1..n-1` itself: O(n^2) channel renders, or a shared cache with ordering hazards between filters | Has it | Has it |
| Opens without the plugin | Yes (missing filter passes through) | **No**: the mix scene becomes a plugin source; obs-websocket and MIDI that target `CH n` items in the scene lose them | **Yes**: the mix scene and `CH n` stay ordinary scenes, items keep their fixed-function mode |
| Cost, all channels basic | Extra render-to-texture per channel | Always owns the render | **Zero**: passes the scene through untouched |
| Cost, k shader channels | k * O(n) renders | n renders + k blend passes | n renders + k blend passes |
| Lane previews | Unchanged | Must be rebuilt | Unchanged (lanes render `CH n FX`) |
| Snapshots | Per-channel filter setting | New format | A string in the existing `blend` field |

A per-channel filter cannot be made correct and cheap; a custom mix source
costs the "plain scenes" property that MIDI, obs-websocket and the README's
model depend on. So: **a "Blend" filter (`pm_vj_compositor`) on the mix
scene**, innermost under `Master`.

### How it works

- The filter holds `blends`: channel scene name -> shader mode key. Only
  shader modes are stored there. The scene item stays Normal so a collection
  opened without the plugin shows the layer, just without the blend.
- Each frame it lists the visible mix items. If none uses a shader mode (or
  the canvas is HDR / the pass is not linear) it calls
  `obs_source_skip_video_filter`: OBS renders the scene exactly as before.
- Otherwise it renders every channel itself, bottom to top, into a
  texture as OBS does for a scene item, and
  - basic modes: draws that texture onto the accumulator with OBS's own
    blend factors (copied from `obs-scene.c`), so they match native
    pixel for pixel (checked: max difference 0 for all seven modes);
  - shader modes: one pass reads accumulator + layer and writes the other
    accumulator (ping-pong) using `data/effects/blend.effect`.
  Finally the accumulator is drawn premultiplied over the target.
- Item transforms are honoured (the layer is re-placed into canvas pixels
  first when it is not identity-aligned).

### Cost

Memory: three canvas-size textures (accumulator x2, layer), plus one when a
channel is transformed. 4K RGBA8 is 33 MB each, about 130 MB; RGBA16F doubles
that. Per frame, the channel renders are the same ones OBS does; each
shader channel adds one fullscreen pass reading two textures and writing one
(about 100 MB of traffic at 4K RGBA8: 8 shader channels at 60 fps is
roughly 50 GB/s, fine on a discrete GPU, tight on integrated). Ideas if
needed: render the bottom normal channel straight into the accumulator,
skip channels at zero opacity, and group consecutive basic channels.

### Colour

OBS 32 composites in linear light (8-bit scenes use sRGB views) and its
scene textures are premultiplied. The effect:

1. reads both textures as linear premultiplied, un-premultiplies;
2. evaluates the blend function on **sRGB-encoded** colour (what
   Photoshop, Resolume and the W3C spec do; option `Blend in gamma space`,
   default on; off evaluates on linear light);
3. mixes with `Co = Cs(1-ab) + Cb(1-as) + as*ab*B(Cb,Cs)`,
   `ao = as + ab - as*ab` in the canvas's linear space.

Luma keys use the gamma-space luma (0.3/0.59/0.11) with a smoothstep
threshold/softness (filter properties, shared by all channels for now).
Stencil, silhouette and luma mask scale the backdrop by the layer's alpha,
inverse alpha, or alpha x luma.

Known limits: HDR canvases (PQ/HLG, scRGB) fall back to native rendering
(shader modes then show as Normal). Translucent pixels inherit OBS's own
nested-scene alpha handling (a straight-alpha PNG at 50% alpha already
darkens in plain OBS because the alpha is applied twice), so soft edges look
the same as native Normal rather than "correct".

### Verification

Read back from a running OBS 32.2.2 (8-bit, 2048x1536), against a numpy
implementation of the W3C formulas.

- Plain image layers (no filters on the source): overlay, soft, hard, linear
  light, pin, difference, exclusion, divide, hue, colour and luminosity
  within about 1 level; saturation and luma key within 2-4; isolated boundary
  pixels differ at the discontinuities of hard mix, vivid light, dodge and
  burn. Stencil and silhouette are exact; luma mask's alpha equals the layer
  luma.
- Real mixer channels (Opacity filters on, a stretched 1920x1080 source that
  carries its own filters, including a third-party shader filter that is not
  sRGB-aware): overlay max 1.1, difference max 1.0, soft light max 1.0 levels
  over the opaque pixels. With no backdrop, overlay, soft light and
  difference reproduce the channel exactly (max difference 0 against
  native rendering).

An earlier version of this note claimed "about 1" from plain images only.
That check missed a bug: the compositor forced framebuffer sRGB on while
rendering the channels, but OBS leaves it off during scene rendering and
switches it on only around its own draws. Sources whose filters are not
sRGB-aware write raw encoded values and relied on that, so they came out
encoded twice (brighter, with a content-dependent scale factor). Framebuffer
sRGB is now enabled only around the compositor's own passes.

## 2. Layer stacks (design)

### Resolume's model, ours

In Resolume a **layer** plays one clip at a time and has a blend mode and
opacity. Stacking comes from several layers, **groups** of layers (a group
has its own blend, opacity and effects) and the **composition** master. Our
channel already maps onto a layer: one source at a time, fader, blend, FX.
What we lack is nesting: a channel cannot hold a stack, and channels cannot
be grouped. Being limited to whole channels does limit us compared with
Resolume's groups, not its layers, so the cheapest fix is groups, not
sub-layers.

### Groups of channels

```
VJ Mix
 +- G 1 (scene, filters: Opacity)        <- the group, blend + opacity
 |    +- CH 1, CH 2, CH 3
 +- CH 4                                 <- ungrouped
 +- G 2 ...
```

- A group is a scene `G n` holding channel scenes, composited by the same
  Blend filter placed on `G n` (the filter is already generic: it
  renders whatever scene it sits on, so groups nest for free; the group's
  own item in the mix gets its blend from the outer filter).
- Group blend and opacity: the `G n` item's mode (stored in the mix scene's
  filter) and an Opacity filter on `G n` mirror channels exactly, so
  the dock can reuse the channel strip widget for a group header.
- Isolated vs pass-through: a group renders its members onto transparent
  first (isolated, like Photoshop's default for groups); a "pass-through"
  flag skips the group and blends members straight onto the mix (needs the
  compositor to flatten the tree, which it can: it already walks items).
- Store: `groups: [{name, members:[ch...], blend, opacity}]` in the mixer
  state; snapshots add the group fields. Old collections have none and
  load unchanged.
- Cost: each isolated group is one more render texture plus one
  composite pass; keep groups shallow.

### Layers inside a channel

`CH n FX` is a scene, so it can already hold several sources, but they
stack in plain Normal. Rather than add a second compositor path, treat a
multi-layer channel as an implicit group: the first layer is the channel,
extra layers are `CH n.2`, `CH n.3` channels inside a group `G`. This
keeps one model (channels, groups) and reuses lanes, MIDI mapping and
snapshots. Only add a per-layer mini-strip in the lane if users ask for
it; Resolume users mostly think in layers and groups, which this covers.

### A/B crossfader

Resolume's crossfade works on layers: each layer has an A/B/none assignment
and one fader scales the A side down and the B side up (opacity or other
curves). Implement as a 0..1 value stored in the mixer state, a per-channel
(and per-group) `side` of `none|A|B`, and one more multiplier on the channel's
Opacity filter: `effective = fader * (side==A ? 1-x : side==B ? x : 1)`.
Because it only multiplies an existing filter, it works with the plain
scene model, with MIDI (one CC) and tempo-synced crossfades (modulate `x`
on the beat). No new compositor work.

### Fit with roadmap 3 (clip grid, columns, decks)

- A **clip grid** cell triggers a source into a channel: the grid's rows are
  channels (or groups' members), cells are library clips. Triggering a
  column triggers the cell in every row, i.e. a bulk `assign`/recall that
  the existing snapshot code already does for one set of channels, so a
  column can be stored as a snapshot restricted to chosen channels.
- A **deck** is a named set of columns; switching deck swaps the
  grid, not the channels.
- Groups give rows structure in the grid exactly as in Arena (a group
  header row that collapses its layers).
- Clip-specific blend or opacity presets are per-clip settings applied on
  trigger through `setBlend` and the opacity filter, so they ride on the
  same fields as snapshots.

### Order of work

1. Groups (state, dock header, nested `Blend` filter, snapshots).
2. Crossfader multiplier and assignments.
3. Grid, decks and per-clip presets on top.

Open questions: whether groups should be one level only for v1;
per-channel luma-key parameters (currently shared); and a faster path for
the common "normal channel at the bottom".
