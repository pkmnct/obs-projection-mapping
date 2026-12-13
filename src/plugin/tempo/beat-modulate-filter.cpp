#include "plugin/tempo/beat-modulate-filter.hpp"

#include "core/tempo.hpp"
#include "plugin/module-paths.hpp"
#include "plugin/tempo/tempo-service.hpp"

#include <obs-module.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <utility>

namespace pm::tempo {

namespace {

enum class Target {
	Opacity,
	Brightness,
	Zoom,
	Setting,
};

struct TargetInfo {
	Target target;
	const char *key;
	const char *label;
};

constexpr TargetInfo kTargets[] = {
	{Target::Opacity, "opacity", "Opacity (%)"},
	{Target::Brightness, "brightness", "Brightness (%)"},
	{Target::Zoom, "zoom", "Zoom in (%)"},
	{Target::Setting, "setting", "A setting of this source or a filter"},
};

Target targetFromKey(const char *key)
{
	for (const TargetInfo &info : kTargets) {
		if (key && std::strcmp(key, info.key) == 0) {
			return info.target;
		}
	}
	return Target::Opacity;
}

constexpr const char *kThisSource = "";

struct Filter {
	obs_source_t *self = nullptr;
	gs_effect_t *effect = nullptr;
	gs_eparam_t *opacityParam = nullptr;
	gs_eparam_t *brightnessParam = nullptr;
	gs_eparam_t *zoomParam = nullptr;

	Target target = Target::Opacity;
	Lfo lfo;
	double low = 0.0, high = 100.0;
	std::string owner; // filter name; empty = the source itself
	std::string setting;

	// Graphics thread (tick and render).
	double value = 0.0;
	double lastWritten = NAN;
};

void update(void *data, obs_data_t *settings)
{
	auto *f = static_cast<Filter *>(data);
	f->target = targetFromKey(obs_data_get_string(settings, "target"));
	f->lfo.shape = shapeFromKey(obs_data_get_string(settings, "shape")).value_or(Shape::Sine);
	f->lfo.periodBeats = obs_data_get_double(settings, "rate");
	f->lfo.phase = obs_data_get_double(settings, "phase");
	f->lfo.width = obs_data_get_double(settings, "width");
	f->lfo.seed = (uint32_t)obs_data_get_int(settings, "seed");
	f->low = obs_data_get_double(settings, "low");
	f->high = obs_data_get_double(settings, "high");
	f->owner = obs_data_get_string(settings, "setting_owner");
	f->setting = obs_data_get_string(settings, "setting_name");
	f->lastWritten = NAN;
}

void *create(obs_data_t *settings, obs_source_t *source)
{
	auto *f = new Filter;
	f->self = source;
	const QByteArray path = moduleDataPath("effects/beat-modulate.effect").toUtf8();
	if (!path.isEmpty()) {
		obs_enter_graphics();
		char *errors = nullptr;
		f->effect = gs_effect_create_from_file(path.constData(), &errors);
		if (!f->effect) {
			blog(LOG_ERROR, "[projection-mapping] beat modulate effect failed: %s", errors ? errors : "?");
		} else {
			f->opacityParam = gs_effect_get_param_by_name(f->effect, "opacity");
			f->brightnessParam = gs_effect_get_param_by_name(f->effect, "brightness");
			f->zoomParam = gs_effect_get_param_by_name(f->effect, "zoom");
		}
		bfree(errors);
		obs_leave_graphics();
	}
	update(f, settings);
	return f;
}

void destroy(void *data)
{
	auto *f = static_cast<Filter *>(data);
	if (f->effect) {
		obs_enter_graphics();
		gs_effect_destroy(f->effect);
		obs_leave_graphics();
	}
	delete f;
}

// The source or filter whose setting is modulated, with a reference; null
// if it is gone or would be this filter.
obs_source_t *settingOwner(Filter *f)
{
	obs_source_t *parent = obs_filter_get_parent(f->self);
	if (!parent) {
		return nullptr;
	}
	if (f->owner.empty()) {
		return obs_source_get_ref(parent);
	}
	obs_source_t *filter = obs_source_get_filter_by_name(parent, f->owner.c_str());
	if (filter == f->self) {
		obs_source_release(filter);
		return nullptr;
	}
	return filter;
}

void writeSetting(Filter *f)
{
	if (f->setting.empty() || !obs_source_enabled(f->self)) {
		return;
	}
	if (!std::isnan(f->lastWritten) && std::abs(f->value - f->lastWritten) < 1e-6) {
		return;
	}
	obs_source_t *owner = settingOwner(f);
	if (!owner) {
		return;
	}
	// Keep the setting's own number type: an int setting given a double
	// reads back as 0 in many sources.
	obs_data_t *current = obs_source_get_settings(owner);
	obs_data_item_t *item = obs_data_item_byname(current, f->setting.c_str());
	const bool isInt = item && obs_data_item_numtype(item) == OBS_DATA_NUM_INT;
	obs_data_item_release(&item);
	obs_data_release(current);

	obs_data_t *change = obs_data_create();
	if (isInt) {
		obs_data_set_int(change, f->setting.c_str(), (long long)std::llround(f->value));
	} else {
		obs_data_set_double(change, f->setting.c_str(), f->value);
	}
	obs_source_update(owner, change);
	obs_data_release(change);
	obs_source_release(owner);
	f->lastWritten = f->value;
}

void tick(void *data, float)
{
	auto *f = static_cast<Filter *>(data);
	Service *service = Service::instance();
	const double beat = service ? service->snapshot().beat : 0.0;
	f->value = f->low + (f->high - f->low) * lfoValue(f->lfo, beat);
	if (f->target == Target::Setting) {
		writeSetting(f);
	}
}

void render(void *data, gs_effect_t *)
{
	auto *f = static_cast<Filter *>(data);
	if (f->target == Target::Setting || !f->effect) {
		obs_source_skip_video_filter(f->self);
		return;
	}
	if (!obs_source_process_filter_begin(f->self, GS_RGBA, OBS_ALLOW_DIRECT_RENDERING)) {
		return;
	}
	const double v = f->value / 100.0;
	float opacity = 1.0f, brightness = 1.0f, zoom = 1.0f;
	switch (f->target) {
	case Target::Opacity:
		opacity = (float)std::clamp(v, 0.0, 1.0);
		break;
	case Target::Brightness:
		brightness = (float)std::max(v, 0.0);
		break;
	case Target::Zoom:
		zoom = (float)std::max(1.0 + v, 0.01);
		break;
	case Target::Setting:
		break;
	}
	gs_effect_set_float(f->opacityParam, opacity);
	gs_effect_set_float(f->brightnessParam, brightness);
	gs_effect_set_float(f->zoomParam, zoom);
	obs_source_process_filter_end(f->self, f->effect, 0, 0);
}

// --- Properties ----------------------------------------------------------------

void fillSettingList(Filter *f, obs_property_t *list, const char *ownerName)
{
	obs_property_list_clear(list);
	obs_property_list_add_string(list, "(choose a setting)", "");
	obs_source_t *parent = obs_filter_get_parent(f->self);
	if (!parent) {
		return;
	}
	obs_source_t *owner = (!ownerName || !*ownerName) ? obs_source_get_ref(parent)
							   : obs_source_get_filter_by_name(parent, ownerName);
	if (!owner || owner == f->self) {
		obs_source_release(owner);
		return;
	}
	obs_properties_t *props = obs_source_properties(owner);
	for (obs_property_t *p = obs_properties_first(props); p; obs_property_next(&p)) {
		const obs_property_type type = obs_property_get_type(p);
		if (type != OBS_PROPERTY_FLOAT && type != OBS_PROPERTY_INT) {
			continue;
		}
		const char *name = obs_property_name(p);
		const char *description = obs_property_description(p);
		std::string label = description && *description ? description : name;
		label += " (";
		label += name;
		label += ")";
		obs_property_list_add_string(list, label.c_str(), name);
	}
	obs_properties_destroy(props);
	obs_source_release(owner);
}

bool targetModified(obs_properties_t *props, obs_property_t *, obs_data_t *settings)
{
	const bool setting = targetFromKey(obs_data_get_string(settings, "target")) == Target::Setting;
	obs_property_set_visible(obs_properties_get(props, "setting_owner"), setting);
	obs_property_set_visible(obs_properties_get(props, "setting_name"), setting);
	return true;
}

bool shapeModified(obs_properties_t *props, obs_property_t *, obs_data_t *settings)
{
	const Shape shape = shapeFromKey(obs_data_get_string(settings, "shape")).value_or(Shape::Sine);
	obs_property_set_visible(obs_properties_get(props, "width"), shape == Shape::Square || shape == Shape::Pulse);
	obs_property_set_visible(obs_properties_get(props, "seed"),
				 shape == Shape::Random || shape == Shape::SmoothRandom);
	return true;
}

bool ownerModified(void *data, obs_properties_t *props, obs_property_t *, obs_data_t *settings)
{
	fillSettingList(static_cast<Filter *>(data), obs_properties_get(props, "setting_name"),
			obs_data_get_string(settings, "setting_owner"));
	return true;
}

obs_properties_t *properties(void *data)
{
	auto *f = static_cast<Filter *>(data);
	obs_properties_t *props = obs_properties_create();

	obs_property_t *target = obs_properties_add_list(props, "target", "Modulate", OBS_COMBO_TYPE_LIST,
							  OBS_COMBO_FORMAT_STRING);
	for (const TargetInfo &info : kTargets) {
		obs_property_list_add_string(target, info.label, info.key);
	}
	obs_property_set_modified_callback(target, targetModified);

	obs_property_t *owner = obs_properties_add_list(props, "setting_owner", "Of", OBS_COMBO_TYPE_LIST,
							 OBS_COMBO_FORMAT_STRING);
	obs_property_list_add_string(owner, "This source", kThisSource);
	if (obs_source_t *parent = obs_filter_get_parent(f->self)) {
		std::pair<Filter *, obs_property_t *> ctx{f, owner};
		obs_source_enum_filters(
			parent,
			[](obs_source_t *, obs_source_t *child, void *param) {
				auto *c = static_cast<std::pair<Filter *, obs_property_t *> *>(param);
				if (child != c->first->self) {
					const char *filterName = obs_source_get_name(child);
					obs_property_list_add_string(c->second, filterName, filterName);
				}
			},
			&ctx);
	}
	obs_property_set_modified_callback2(owner, ownerModified, f);

	obs_property_t *settingList = obs_properties_add_list(props, "setting_name", "Setting", OBS_COMBO_TYPE_LIST,
							       OBS_COMBO_FORMAT_STRING);
	fillSettingList(f, settingList, f->owner.c_str());

	obs_property_t *shape = obs_properties_add_list(props, "shape", "Shape", OBS_COMBO_TYPE_LIST,
							 OBS_COMBO_FORMAT_STRING);
	for (int i = 0; i < kShapeCount; ++i) {
		obs_property_list_add_string(shape, shapeLabel((Shape)i), shapeKey((Shape)i));
	}
	obs_property_set_modified_callback(shape, shapeModified);

	obs_property_t *rate = obs_properties_add_list(props, "rate", "Every", OBS_COMBO_TYPE_LIST,
							OBS_COMBO_FORMAT_FLOAT);
	for (const Division &d : kDivisions) {
		obs_property_list_add_float(rate, d.label, d.beats);
	}

	obs_properties_add_float_slider(props, "phase", "Phase (part of the period)", 0.0, 1.0, 0.01);
	obs_properties_add_float_slider(props, "width", "Width (part of the period)", 0.01, 1.0, 0.01);
	obs_properties_add_int(props, "seed", "Random seed", 0, 9999, 1);
	obs_properties_add_float(props, "low", "Low", -100000.0, 100000.0, 0.1);
	obs_properties_add_float(props, "high", "High", -100000.0, 100000.0, 0.1);
	return props;
}

void defaults(obs_data_t *settings)
{
	obs_data_set_default_string(settings, "target", "opacity");
	obs_data_set_default_string(settings, "shape", shapeKey(Shape::Pulse));
	obs_data_set_default_double(settings, "rate", 1.0);
	obs_data_set_default_double(settings, "phase", 0.0);
	obs_data_set_default_double(settings, "width", 0.5);
	obs_data_set_default_int(settings, "seed", 0);
	obs_data_set_default_double(settings, "low", 0.0);
	obs_data_set_default_double(settings, "high", 100.0);
	obs_data_set_default_string(settings, "setting_owner", kThisSource);
	obs_data_set_default_string(settings, "setting_name", "");
}

const char *name(void *)
{
	return "Beat Modulate";
}

} // namespace

void registerBeatModulateFilter()
{
	obs_source_info info = {};
	info.id = "pm_beat_modulate";
	info.type = OBS_SOURCE_TYPE_FILTER;
	info.output_flags = OBS_SOURCE_VIDEO;
	info.get_name = name;
	info.create = create;
	info.destroy = destroy;
	info.update = update;
	info.get_defaults = defaults;
	info.get_properties = properties;
	info.video_tick = tick;
	info.video_render = render;
	obs_register_source(&info);
}

} // namespace pm::tempo
