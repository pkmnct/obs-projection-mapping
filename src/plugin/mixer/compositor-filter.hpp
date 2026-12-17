#pragma once

#include <obs.h>

#include <string>

// "VJ Compositor": a video filter for the mix scene that draws the shader
// blend modes (overlay, soft light, HSL, luma key, ...) the scene items
// cannot do. See docs/layer-stacks.md ("Blend architecture").
//
// It holds one blend mode per channel (by channel scene name). While no
// visible channel uses a shader mode it passes the scene through untouched
// (zero cost). Otherwise it renders each channel itself, bottom to top, and
// composites with data/effects/blend.effect. Channels with OBS's own modes
// keep them, so a collection opened without the plugin still looks right
// except for the shader modes, which fall back to Normal.

namespace pm::mixer {

void registerCompositorFilter();

constexpr const char *kCompositorFilterId = "pm_vj_compositor";

// The shader blend key stored for `channel` ("" when it has none).
std::string compositorBlend(obs_source_t *filter, const char *channel);
// Sets or (empty key) clears a channel's shader blend.
void setCompositorBlend(obs_source_t *filter, const char *channel, const char *key);

} // namespace pm::mixer
