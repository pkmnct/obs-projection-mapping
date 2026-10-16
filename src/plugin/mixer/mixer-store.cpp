#include "plugin/mixer/mixer-store.hpp"

#include <algorithm>
#include <cstring>

namespace pm {

namespace {

constexpr int kFormatVersion = 1;

std::string getString(obs_data_t *data, const char *key)
{
	const char *value = obs_data_get_string(data, key);
	return value ? value : "";
}

void placementToData(obs_data_t *d, const SourcePlacement &p)
{
	obs_data_set_string(d, "fit", fitModeName(p.fit));
	obs_data_set_double(d, "pos_x", p.posX);
	obs_data_set_double(d, "pos_y", p.posY);
	obs_data_set_double(d, "rot", p.rot);
	obs_data_set_double(d, "scale_x", p.scaleX);
	obs_data_set_double(d, "scale_y", p.scaleY);
	obs_data_set_double(d, "scale_ref_height", p.scaleRefHeight);
	obs_data_set_int(d, "alignment", p.alignment);
	obs_data_set_int(d, "bounds_type", (int)p.boundsType);
	obs_data_set_int(d, "bounds_alignment", p.boundsAlignment);
	obs_data_set_double(d, "bounds_x", p.boundsX);
	obs_data_set_double(d, "bounds_y", p.boundsY);
	obs_data_set_bool(d, "crop_to_bounds", p.cropToBounds);
	obs_data_set_int(d, "crop_left", p.cropLeft);
	obs_data_set_int(d, "crop_top", p.cropTop);
	obs_data_set_int(d, "crop_right", p.cropRight);
	obs_data_set_int(d, "crop_bottom", p.cropBottom);
}

SourcePlacement placementFromData(obs_data_t *d)
{
	SourcePlacement p;
	obs_data_set_default_double(d, "scale_x", 1.0);
	obs_data_set_default_double(d, "scale_y", 1.0);
	obs_data_set_default_int(d, "alignment", kAlignTopLeft);
	p.fit = fitModeFromName(obs_data_get_string(d, "fit"));
	p.posX = obs_data_get_double(d, "pos_x");
	p.posY = obs_data_get_double(d, "pos_y");
	p.rot = obs_data_get_double(d, "rot");
	p.scaleX = obs_data_get_double(d, "scale_x");
	p.scaleY = obs_data_get_double(d, "scale_y");
	p.scaleRefHeight = obs_data_get_double(d, "scale_ref_height");
	p.alignment = (uint32_t)obs_data_get_int(d, "alignment");
	const long long bounds = obs_data_get_int(d, "bounds_type");
	p.boundsType = bounds >= 0 && bounds <= (long long)BoundsType::MaxOnly ? (BoundsType)bounds : BoundsType::None;
	p.boundsAlignment = (uint32_t)obs_data_get_int(d, "bounds_alignment");
	p.boundsX = obs_data_get_double(d, "bounds_x");
	p.boundsY = obs_data_get_double(d, "bounds_y");
	p.cropToBounds = obs_data_get_bool(d, "crop_to_bounds");
	p.cropLeft = (int)obs_data_get_int(d, "crop_left");
	p.cropTop = (int)obs_data_get_int(d, "crop_top");
	p.cropRight = (int)obs_data_get_int(d, "crop_right");
	p.cropBottom = (int)obs_data_get_int(d, "crop_bottom");
	return p;
}

void settingsToData(obs_data_t *d, const MixerSettings &s)
{
	obs_data_set_string(d, "mix_scene", s.mixScene.c_str());
	obs_data_set_string(d, "grid_shader", s.gridShader.c_str());
	obs_data_set_string(d, "distort_shader", s.distortShader.c_str());
	obs_data_set_int(d, "channel_count", s.channelCount);
	obs_data_set_int(d, "transition_ms", s.transitionMs);
	obs_data_set_int(d, "blackout_ms", s.blackoutMs);
	obs_data_set_int(d, "preview_fps", s.previewFps);
	obs_data_set_bool(d, "live_previews", s.livePreviews);
	obs_data_set_bool(d, "snapshots_include_levels", s.snapshotsIncludeLevels);
	obs_data_set_string(d, "default_fit", fitModeName(s.defaultFit));
}

MixerSettings settingsFromData(obs_data_t *d)
{
	MixerSettings s;
	if (!d) {
		return s;
	}
	// Missing keys keep the defaults.
	obs_data_set_default_string(d, "mix_scene", s.mixScene.c_str());
	obs_data_set_default_string(d, "grid_shader", s.gridShader.c_str());
	obs_data_set_default_string(d, "distort_shader", s.distortShader.c_str());
	obs_data_set_default_int(d, "channel_count", s.channelCount);
	obs_data_set_default_int(d, "transition_ms", s.transitionMs);
	obs_data_set_default_int(d, "blackout_ms", s.blackoutMs);
	obs_data_set_default_int(d, "preview_fps", s.previewFps);
	obs_data_set_default_bool(d, "live_previews", s.livePreviews);
	obs_data_set_default_bool(d, "snapshots_include_levels", s.snapshotsIncludeLevels);
	obs_data_set_default_string(d, "default_fit", fitModeName(s.defaultFit));
	s.mixScene = getString(d, "mix_scene");
	s.gridShader = getString(d, "grid_shader");
	s.distortShader = getString(d, "distort_shader");
	s.channelCount = std::clamp((int)obs_data_get_int(d, "channel_count"), 1, kMaxChannels);
	s.transitionMs = std::max(0, (int)obs_data_get_int(d, "transition_ms"));
	s.blackoutMs = std::max(0, (int)obs_data_get_int(d, "blackout_ms"));
	s.previewFps = std::clamp((int)obs_data_get_int(d, "preview_fps"), 1, 60);
	s.livePreviews = obs_data_get_bool(d, "live_previews");
	s.snapshotsIncludeLevels = obs_data_get_bool(d, "snapshots_include_levels");
	const FitMode fit = fitModeFromName(obs_data_get_string(d, "default_fit"));
	s.defaultFit = fit == FitMode::Free ? MixerSettings{}.defaultFit : fit;
	return s;
}

void channelSnapshotToData(obs_data_t *d, const ChannelSnapshot &c)
{
	obs_data_set_string(d, "source", c.sourceUuid.c_str());
	obs_data_set_string(d, "blend", c.blendMode.c_str());
	obs_data_set_string(d, "color", c.colorJson.c_str());
	obs_data_set_string(d, "grid", c.gridJson.c_str());
	obs_data_set_string(d, "distort", c.distortJson.c_str());
	obs_data_set_string(d, "key", c.keyJson.c_str());
	obs_data_set_bool(d, "has_levels", c.hasLevels);
	obs_data_set_double(d, "opacity", c.opacity);
	obs_data_set_bool(d, "visible", c.visible);
}

ChannelSnapshot channelSnapshotFromData(obs_data_t *d)
{
	obs_data_set_default_string(d, "blend", "normal");
	obs_data_set_default_double(d, "opacity", 1.0);
	obs_data_set_default_bool(d, "visible", true);
	ChannelSnapshot c;
	c.sourceUuid = getString(d, "source");
	c.blendMode = getString(d, "blend");
	c.colorJson = getString(d, "color");
	c.gridJson = getString(d, "grid");
	c.distortJson = getString(d, "distort");
	c.keyJson = getString(d, "key");
	c.hasLevels = obs_data_get_bool(d, "has_levels");
	c.opacity = obs_data_get_double(d, "opacity");
	c.visible = obs_data_get_bool(d, "visible");
	return c;
}

template<typename T, typename F> void setArray(obs_data_t *data, const char *key, const std::vector<T> &items, F write)
{
	obs_data_array_t *array = obs_data_array_create();
	for (const T &item : items) {
		obs_data_t *d = obs_data_create();
		write(d, item);
		obs_data_array_push_back(array, d);
		obs_data_release(d);
	}
	obs_data_set_array(data, key, array);
	obs_data_array_release(array);
}

template<typename F> void forEachItem(obs_data_t *data, const char *key, F read)
{
	obs_data_array_t *array = obs_data_get_array(data, key);
	const size_t count = obs_data_array_count(array);
	for (size_t i = 0; i < count; ++i) {
		obs_data_t *d = obs_data_array_item(array, i);
		read(d);
		obs_data_release(d);
	}
	obs_data_array_release(array);
}

} // namespace

const char *fitModeName(FitMode fit)
{
	switch (fit) {
	case FitMode::Free:
		return "free";
	case FitMode::Fit:
		return "fit";
	case FitMode::Fill:
		return "fill";
	case FitMode::Stretch:
		return "stretch";
	}
	return "fit";
}

FitMode fitModeFromName(const char *name)
{
	if (!name) {
		return FitMode::Fit;
	}
	if (strcmp(name, "free") == 0) {
		return FitMode::Free;
	}
	if (strcmp(name, "fill") == 0) {
		return FitMode::Fill;
	}
	if (strcmp(name, "stretch") == 0) {
		return FitMode::Stretch;
	}
	return FitMode::Fit;
}

obs_data_t *mixerToData(const MixerState &state)
{
	obs_data_t *data = obs_data_create();
	obs_data_set_int(data, "version", kFormatVersion);
	obs_data_set_bool(data, "configured", state.configured);
	obs_data_set_double(data, "master_level", state.masterLevel);

	obs_data_t *settings = obs_data_create();
	settingsToData(settings, state.settings);
	obs_data_set_obj(data, "settings", settings);
	obs_data_release(settings);

	setArray(data, "channels", state.channels, [](obs_data_t *d, const Channel &c) {
		obs_data_set_string(d, "source", c.sourceUuid.c_str());
		obs_data_set_int(d, "transition_ms", c.transitionMs);
	});

	std::vector<std::pair<std::string, SourcePlacement>> placements(state.placements.begin(),
									 state.placements.end());
	setArray(data, "placements", placements, [](obs_data_t *d, const auto &entry) {
		obs_data_set_string(d, "source", entry.first.c_str());
		placementToData(d, entry.second);
	});

	setArray(data, "library", state.library,
		 [](obs_data_t *d, const std::string &uuid) { obs_data_set_string(d, "source", uuid.c_str()); });

	setArray(data, "snapshots", state.snapshots, [](obs_data_t *d, const Snapshot &s) {
		obs_data_set_string(d, "name", s.name.c_str());
		setArray(d, "channels", s.channels, channelSnapshotToData);
	});
	return data;
}

MixerState mixerFromData(obs_data_t *data)
{
	MixerState state;
	if (!data) {
		return state;
	}

	const long long version = obs_data_get_int(data, "version");
	if (version > kFormatVersion) {
		blog(LOG_WARNING,
		     "[vj-mixer] mixer was saved by a newer version (format %lld, this build reads %d); "
		     "unknown settings will be dropped on save",
		     version, kFormatVersion);
	}

	obs_data_set_default_double(data, "master_level", 1.0);
	state.configured = obs_data_get_bool(data, "configured");
	state.masterLevel = std::clamp(obs_data_get_double(data, "master_level"), 0.0, 1.0);

	obs_data_t *settings = obs_data_get_obj(data, "settings");
	state.settings = settingsFromData(settings);
	obs_data_release(settings);
	// Builds before the default changed to "VJ Mix" saved "Main Scene" even
	// in collections never set up; only set-up ones keep it.
	if (!state.configured && state.settings.mixScene == "Main Scene") {
		state.settings.mixScene = MixerSettings{}.mixScene;
	}

	forEachItem(data, "channels", [&](obs_data_t *d) {
		if (state.channels.size() >= (size_t)kMaxChannels) {
			return;
		}
		obs_data_set_default_int(d, "transition_ms", -1);
		Channel c;
		c.sourceUuid = getString(d, "source");
		c.transitionMs = std::max(-1, (int)obs_data_get_int(d, "transition_ms"));
		state.channels.push_back(std::move(c));
	});
	// The shown count can never exceed the channels that exist.
	setChannelCount(state, state.settings.channelCount);

	forEachItem(data, "placements", [&](obs_data_t *d) {
		std::string uuid = getString(d, "source");
		if (!uuid.empty()) {
			state.placements[uuid] = placementFromData(d);
		}
	});

	forEachItem(data, "library", [&](obs_data_t *d) { addToLibrary(state, getString(d, "source")); });
	// Loaded sources are always in the library.
	for (const Channel &c : state.channels) {
		addToLibrary(state, c.sourceUuid);
	}

	forEachItem(data, "snapshots", [&](obs_data_t *d) {
		Snapshot s;
		s.name = getString(d, "name");
		forEachItem(d, "channels", [&](obs_data_t *cd) { s.channels.push_back(channelSnapshotFromData(cd)); });
		state.snapshots.push_back(std::move(s));
	});
	return state;
}

} // namespace pm
