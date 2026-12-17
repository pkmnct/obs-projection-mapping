#pragma once

#include <string_view>

// Blend modes of the VJ Mixer, with no OBS or Qt dependency.
//
// Two kinds exist. Fixed-function modes are OBS's own scene-item blending
// (they work in any scene collection, with or without this plugin). Shader
// modes need the layers below as a texture, so the VJ Compositor filter on
// the mix scene (plugin/mixer/compositor-filter.cpp) draws them with
// data/effects/blend.effect. `shaderMode` is the `mode` id in that file.

namespace pm::blend {

struct Info {
	const char *key;    // stored in snapshots and settings
	const char *label;  // shown in the dock
	int shaderMode;     // 0 = OBS fixed-function blending, else the effect's mode id
	const char *group;  // the dock separates groups
};

inline constexpr Info kModes[] = {
	{"normal", "Normal", 0, "Basic"},
	{"additive", "Add", 0, "Basic"},
	{"subtract", "Subtract", 0, "Basic"},
	{"screen", "Screen", 0, "Basic"},
	{"multiply", "Multiply", 0, "Basic"},
	{"lighten", "Lighten", 0, "Basic"},
	{"darken", "Darken", 0, "Basic"},

	{"overlay", "Overlay", 1, "Contrast"},
	{"soft_light", "Soft light", 2, "Contrast"},
	{"hard_light", "Hard light", 3, "Contrast"},
	{"vivid_light", "Vivid light", 4, "Contrast"},
	{"linear_light", "Linear light", 5, "Contrast"},
	{"pin_light", "Pin light", 6, "Contrast"},
	{"hard_mix", "Hard mix", 7, "Contrast"},

	{"difference", "Difference", 8, "Comparative"},
	{"exclusion", "Exclusion", 9, "Comparative"},
	{"color_dodge", "Colour dodge", 10, "Comparative"},
	{"color_burn", "Colour burn", 11, "Comparative"},
	{"linear_burn", "Linear burn", 12, "Comparative"},
	{"divide", "Divide", 13, "Comparative"},

	{"hue", "Hue", 14, "Colour"},
	{"saturation", "Saturation", 15, "Colour"},
	{"color", "Colour", 16, "Colour"},
	{"luminosity", "Luminosity", 17, "Colour"},

	{"luma_key", "Luma key", 18, "Key and mask"},
	{"luma_key_inverse", "Luma key (inverse)", 19, "Key and mask"},
	{"stencil", "Stencil (keep below where opaque)", 20, "Key and mask"},
	{"silhouette", "Silhouette (cut out below)", 21, "Key and mask"},
	{"luma_mask", "Luma mask (below, by brightness)", 22, "Key and mask"},
};

inline constexpr int kModeCount = (int)(sizeof(kModes) / sizeof(kModes[0]));

// The mode with this key, or null if unknown (e.g. from a newer version).
constexpr const Info *find(std::string_view key)
{
	for (const Info &m : kModes) {
		if (key == m.key) {
			return &m;
		}
	}
	return nullptr;
}

constexpr bool isShader(std::string_view key)
{
	const Info *m = find(key);
	return m && m->shaderMode != 0;
}

} // namespace pm::blend
