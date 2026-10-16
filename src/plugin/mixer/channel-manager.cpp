#include "plugin/mixer/channel-manager.hpp"

#include <obs-frontend-api.h>
#include <util/config-file.h>

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStringList>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace pm {

static_assert((int)BoundsType::None == OBS_BOUNDS_NONE && (int)BoundsType::Stretch == OBS_BOUNDS_STRETCH &&
		      (int)BoundsType::ScaleInner == OBS_BOUNDS_SCALE_INNER &&
		      (int)BoundsType::ScaleOuter == OBS_BOUNDS_SCALE_OUTER &&
		      (int)BoundsType::MaxOnly == OBS_BOUNDS_MAX_ONLY,
	      "core BoundsType must mirror obs_bounds_type");
static_assert(kAlignTopLeft == (OBS_ALIGN_LEFT | OBS_ALIGN_TOP), "core alignment must mirror libobs");

namespace {

// Filter names. obs-midi-mg binds to them by name, so they are fixed.
constexpr const char *kColorFilter = "Color Correction";
constexpr const char *kGridFilter = "Grid";
constexpr const char *kDistortFilter = "Distort";
constexpr const char *kKeyFilter = "Chroma Key";
constexpr const char *kOpacityFilter = "Opacity";
constexpr const char *kMasterFilter = "Master";

constexpr const char *kColorFilterId = "color_filter_v2";
constexpr const char *kShaderFilterId = "shader_filter";
constexpr const char *kKeyFilterId = "chroma_key_filter_v2";

// The colour a key type stands for, as chroma-key-filter.c resolves it.
uint32_t keyPresetColor(const char *type, uint32_t custom)
{
	if (strcmp(type, "green") == 0) {
		return 0x00FF00;
	}
	if (strcmp(type, "blue") == 0) {
		return 0xFF9900;
	}
	if (strcmp(type, "magenta") == 0) {
		return 0xFF00FF;
	}
	return custom & 0xFFFFFF;
}

struct BlendName {
	obs_blending_type type;
	const char *name;
};

constexpr BlendName kBlendNames[] = {
	{OBS_BLEND_NORMAL, "normal"},     {OBS_BLEND_ADDITIVE, "additive"}, {OBS_BLEND_SUBTRACT, "subtract"},
	{OBS_BLEND_SCREEN, "screen"},     {OBS_BLEND_MULTIPLY, "multiply"}, {OBS_BLEND_LIGHTEN, "lighten"},
	{OBS_BLEND_DARKEN, "darken"},
};

const char *blendName(obs_blending_type type)
{
	for (const BlendName &b : kBlendNames) {
		if (b.type == type) {
			return b.name;
		}
	}
	return "normal";
}

obs_blending_type blendType(const std::string &name)
{
	for (const BlendName &b : kBlendNames) {
		if (name == b.name) {
			return b.type;
		}
	}
	return OBS_BLEND_NORMAL;
}

bool isScene(obs_source_t *source)
{
	return source && obs_scene_from_source(source) != nullptr;
}

std::string uuidOf(obs_source_t *source)
{
	const char *uuid = source ? obs_source_get_uuid(source) : nullptr;
	return uuid ? uuid : "";
}

PixelTransform itemTransform(obs_sceneitem_t *item)
{
	obs_transform_info info;
	obs_sceneitem_get_info2(item, &info);
	obs_sceneitem_crop crop;
	obs_sceneitem_get_crop(item, &crop);
	PixelTransform t;
	t.posX = info.pos.x;
	t.posY = info.pos.y;
	t.rot = info.rot;
	t.scaleX = info.scale.x;
	t.scaleY = info.scale.y;
	t.alignment = info.alignment;
	t.boundsType = (BoundsType)info.bounds_type;
	t.boundsAlignment = info.bounds_alignment;
	t.boundsX = info.bounds.x;
	t.boundsY = info.bounds.y;
	t.cropToBounds = info.crop_to_bounds;
	t.cropLeft = crop.left;
	t.cropTop = crop.top;
	t.cropRight = crop.right;
	t.cropBottom = crop.bottom;
	return t;
}

void setItemTransform(obs_sceneitem_t *item, const PixelTransform &t)
{
	obs_transform_info info = {};
	vec2_set(&info.pos, (float)t.posX, (float)t.posY);
	info.rot = (float)t.rot;
	vec2_set(&info.scale, (float)t.scaleX, (float)t.scaleY);
	info.alignment = t.alignment;
	info.bounds_type = (obs_bounds_type)t.boundsType;
	info.bounds_alignment = t.boundsAlignment;
	vec2_set(&info.bounds, (float)t.boundsX, (float)t.boundsY);
	info.crop_to_bounds = t.cropToBounds;
	obs_sceneitem_crop crop = {t.cropLeft, t.cropTop, t.cropRight, t.cropBottom};
	obs_sceneitem_defer_update_begin(item);
	obs_sceneitem_set_info2(item, &info);
	obs_sceneitem_set_crop(item, &crop);
	obs_sceneitem_defer_update_end(item);
}

bool sameFit(const PixelTransform &a, const PixelTransform &b)
{
	auto near = [](double x, double y) { return std::abs(x - y) < 0.5; };
	return a.boundsType == b.boundsType && near(a.boundsX, b.boundsX) && near(a.boundsY, b.boundsY) &&
	       near(a.posX, b.posX) && near(a.posY, b.posY) && near(a.rot, b.rot) && a.alignment == b.alignment &&
	       a.cropToBounds == b.cropToBounds;
}

// Items of a scene, bottom first, without references.
std::vector<obs_sceneitem_t *> sceneItems(obs_scene_t *scene)
{
	std::vector<obs_sceneitem_t *> items;
	if (!scene) {
		return items;
	}
	obs_scene_enum_items(
		scene,
		[](obs_scene_t *, obs_sceneitem_t *item, void *param) {
			static_cast<std::vector<obs_sceneitem_t *> *>(param)->push_back(item);
			return true;
		},
		&items);
	return items;
}

OBSSourceAutoRelease ensureScene(const std::string &name, bool *conflict = nullptr)
{
	OBSSourceAutoRelease existing = obs_get_source_by_name(name.c_str());
	if (existing) {
		if (isScene(existing)) {
			return existing;
		}
		blog(LOG_WARNING, "[vj-mixer] \"%s\" exists but is not a scene; rename it to use the mixer",
		     name.c_str());
		if (conflict) {
			*conflict = true;
		}
		return nullptr;
	}
	// The frontend adds new public scenes to the bottom of the scene list
	// and keeps them alive.
	obs_scene_t *scene = obs_scene_create(name.c_str());
	OBSSourceAutoRelease source = obs_source_get_ref(obs_scene_get_source(scene));
	obs_scene_release(scene);
	return source;
}

OBSSourceAutoRelease ensureFilter(obs_source_t *parent, const char *name, const char *id, obs_data_t *settings,
				  bool enabled)
{
	OBSSourceAutoRelease filter = obs_source_get_filter_by_name(parent, name);
	if (!filter) {
		filter = obs_source_create_private(id, name, settings);
		if (!filter) {
			return nullptr;
		}
		obs_source_set_enabled(filter, enabled);
		obs_source_filter_add(parent, filter);
	}
	return filter;
}

// Puts a filter at `position` in applied order (0 = applied first).
// libobs stores filters outermost first, so that is index count-1-position.
void placeFilter(obs_source_t *parent, obs_source_t *filter, size_t position, bool fromEnd = false)
{
	if (!filter) {
		return;
	}
	const size_t count = obs_source_filter_count(parent);
	if (position >= count) {
		return;
	}
	const size_t index = fromEnd ? position : count - 1 - position;
	if (obs_source_filter_get_index(parent, filter) != (int)index) {
		obs_source_filter_set_index(parent, filter, index);
	}
}

double settingDouble(obs_source_t *source, const char *key, double fallback)
{
	if (!source) {
		return fallback;
	}
	OBSDataAutoRelease settings = obs_source_get_settings(source);
	if (!obs_data_has_user_value(settings, key) && !obs_data_has_default_value(settings, key)) {
		return fallback;
	}
	return obs_data_get_double(settings, key);
}

// Folds the fader-driven opacity and hue of a migrated source into the
// given values and resets them on the source: from now on the channel
// owns them. Handles v1 (0..100) and v2 (0..1) opacity filters.
void takeSourceLevels(obs_source_t *source, double &opacity, double &hue, QStringList &report)
{
	struct Context {
		double *opacity;
		double *hue;
		QStringList *report;
		const char *sourceName;
	} ctx{&opacity, &hue, &report, obs_source_get_name(source)};

	obs_source_enum_filters(
		source,
		[](obs_source_t *, obs_source_t *filter, void *param) {
			auto *c = static_cast<Context *>(param);
			const char *name = obs_source_get_name(filter);
			const bool color = strcmp(name, kColorFilter) == 0;
			if (!color && strcmp(name, kOpacityFilter) != 0) {
				return;
			}
			OBSDataAutoRelease settings = obs_source_get_settings(filter);
			OBSDataAutoRelease changes = obs_data_create();
			QStringList moved;
			if (obs_data_has_user_value(settings, "opacity")) {
				const bool v2 = strstr(obs_source_get_id(filter), "_v2") != nullptr;
				const double value = v2 ? obs_data_get_double(settings, "opacity")
							: obs_data_get_int(settings, "opacity") / 100.0;
				*c->opacity *= std::clamp(value, 0.0, 1.0);
				if (v2) {
					obs_data_set_double(changes, "opacity", 1.0);
				} else {
					obs_data_set_int(changes, "opacity", 100);
				}
				moved << QString("opacity %1").arg(value, 0, 'f', 2);
			}
			if (color && obs_data_has_user_value(settings, "hue_shift")) {
				*c->hue = obs_data_get_double(settings, "hue_shift");
				obs_data_set_double(changes, "hue_shift", 0.0);
				moved << QString("hue %1").arg(*c->hue, 0, 'f', 1);
			}
			if (!moved.isEmpty()) {
				obs_source_update(filter, changes);
				*c->report << QString("  %1 / %2: reset %3")
						      .arg(c->sourceName, name, moved.join(", "));
			}
		},
		&ctx);
}

} // namespace

ChannelManager::ChannelManager(QObject *parent)
	: QObject(parent),
	  saveTimer_(new QTimer(this)),
	  canvasTimer_(new QTimer(this)),
	  masterTimer_(new QTimer(this))
{
	// Assignments live in the scene collection; debounce so dragging a
	// slider does not trigger a save per step.
	saveTimer_->setSingleShot(true);
	saveTimer_->setInterval(1000);
	connect(saveTimer_, &QTimer::timeout, this, [] { obs_frontend_save(); });

	// libobs has no canvas-resize signal; profile switches and Settings >
	// Video both land here within a second.
	canvasTimer_->setInterval(1000);
	connect(canvasTimer_, &QTimer::timeout, this, &ChannelManager::checkCanvas);
	canvasTimer_->start();

	masterTimer_->setInterval(16);
	connect(masterTimer_, &QTimer::timeout, this, [this] {
		const qint64 elapsed = QDateTime::currentMSecsSinceEpoch() - masterStartMs_;
		const double t = masterDurationMs_ > 0 ? std::min(1.0, (double)elapsed / masterDurationMs_) : 1.0;
		OBSSourceAutoRelease mix = mixSource();
		OBSSourceAutoRelease master = mix ? obs_source_get_filter_by_name(mix, kMasterFilter) : nullptr;
		updateFilter(master, "opacity", masterFrom_ + (masterTo_ - masterFrom_) * t);
		if (t >= 1.0) {
			masterTimer_->stop();
		}
	});
}

ChannelManager::~ChannelManager()
{
	detach();
}

// --- State and lifecycle -----------------------------------------------------

MixerState ChannelManager::stateForSave()
{
	if (state_.configured) {
		for (int ch = 1; ch <= shownCount(); ++ch) {
			capturePlacement(ch);
		}
	}
	return state_;
}

void ChannelManager::setState(MixerState state)
{
	detach();
	state_ = std::move(state);
	const unsigned generation = ++generation_;
	// Sources may still be finishing their load; attach once the event loop
	// runs again.
	QMetaObject::invokeMethod(
		this,
		[this, generation] {
			if (generation == generation_) {
				attach();
			}
		},
		Qt::QueuedConnection);
	emit structureChanged();
	emit snapshotsChanged();
}

void ChannelManager::setSettings(const MixerSettings &settings)
{
	const bool countChanged = settings.channelCount != state_.settings.channelCount;
	state_.settings = settings;
	setChannelCount(state_, settings.channelCount);
	if (state_.configured) {
		ensureStructure();
		if (countChanged) {
			applyHiddenChannels();
		}
		watch();
	}
	edited();
	emit structureChanged();
}

void ChannelManager::attach()
{
	attaching_ = true;
	lastCanvas_ = canvasSize();
	if (state_.configured) {
		ensureStructure();
		watch();
		// The Master filter is the truth (MIDI may have moved it); keep the
		// saved level only if the filter is at zero, e.g. saved mid-blackout.
		OBSSourceAutoRelease mix = mixSource();
		OBSSourceAutoRelease master = mix ? obs_source_get_filter_by_name(mix, kMasterFilter) : nullptr;
		const double level = settingDouble(master, "opacity", state_.masterLevel);
		if (level > 0.0) {
			state_.masterLevel = level;
		} else {
			updateFilter(master, "opacity", state_.masterLevel);
		}
	}
	attaching_ = false;
	emit structureChanged();
	emit controlsChanged();
	emit masterChanged();
}

void ChannelManager::detach()
{
	signals_.clear();
	for (auto &[channel, swap] : pendingSwaps_) {
		delete swap.timer;
	}
	pendingSwaps_.clear();
	masterTimer_->stop();
	blackout_ = false;
}

void ChannelManager::resetForCollectionChange()
{
	++generation_;
	saveTimer_->stop();
	detach();
	state_ = MixerState{};
	emit structureChanged();
	emit snapshotsChanged();
}

void ChannelManager::shutdown()
{
	++generation_;
	saveTimer_->stop();
	canvasTimer_->stop();
	detach();
}

void ChannelManager::edited()
{
	if (!attaching_) {
		saveTimer_->start();
	}
}

// --- Structure ---------------------------------------------------------------

bool ChannelManager::shaderFilterAvailable() const
{
	return obs_source_get_display_name(kShaderFilterId) != nullptr;
}

bool ChannelManager::gridShaderFound() const
{
	return QFileInfo::exists(QString::fromStdString(state_.settings.gridShader));
}

bool ChannelManager::distortShaderFound() const
{
	return QFileInfo::exists(QString::fromStdString(state_.settings.distortShader));
}

void ChannelManager::ensureStructure()
{
	if (!state_.configured) {
		return;
	}
	setChannelCount(state_, state_.settings.channelCount);
	for (int ch = 1; ch <= shownCount(); ++ch) {
		ensureChannel(ch);
	}
	ensureLibrary();
	ensureMaster();
}

void ChannelManager::ensureChannel(int ch)
{
	// CH n FX: the source and the channel effects, applied in a fixed order.
	OBSSourceAutoRelease fx = ensureScene(channelFxSceneName(ch));
	if (!fx) {
		return;
	}
	OBSDataAutoRelease noSettings = obs_data_create();
	// Off until wanted; first, so it keys the source before hue shifts it.
	ensureFilter(fx, kKeyFilter, kKeyFilterId, noSettings, false);
	OBSSourceAutoRelease key = keyFilter(ch); // one of another type keeps its place
	OBSSourceAutoRelease color = ensureFilter(fx, kColorFilter, kColorFilterId, noSettings, true);
	OBSSourceAutoRelease grid, distort;
	if (shaderFilterAvailable()) {
		if (gridShaderFound()) {
			OBSDataAutoRelease s = obs_data_create();
			obs_data_set_bool(s, "from_file", true);
			obs_data_set_string(s, "shader_file_name", state_.settings.gridShader.c_str());
			obs_data_set_int(s, "gridWidth", 2);
			obs_data_set_int(s, "gridHeight", 2);
			grid = ensureFilter(fx, kGridFilter, kShaderFilterId, s, false);
		}
		if (distortShaderFound()) {
			OBSDataAutoRelease s = obs_data_create();
			obs_data_set_bool(s, "from_file", true);
			obs_data_set_string(s, "shader_file_name", state_.settings.distortShader.c_str());
			obs_data_set_double(s, "threshold", 0.0);
			obs_data_set_double(s, "Alpha_Percentage", 100.0);
			distort = ensureFilter(fx, kDistortFilter, kShaderFilterId, s, false);
		}
	}
	size_t position = 0;
	for (obs_source_t *f : {key.Get(), color.Get(), grid.Get(), distort.Get()}) {
		if (f) {
			placeFilter(fx, f, position++);
		}
	}

	// CH n: only the Opacity filter (the fader), always applied last.
	OBSSourceAutoRelease chSource = ensureScene(channelSceneName(ch));
	if (!chSource) {
		return;
	}
	OBSDataAutoRelease opaque = obs_data_create();
	obs_data_set_double(opaque, "opacity", 1.0);
	OBSSourceAutoRelease opacity = ensureFilter(chSource, kOpacityFilter, kColorFilterId, opaque, true);
	placeFilter(chSource, opacity, 0, true);

	obs_scene_t *chScene = obs_scene_from_source(chSource);
	if (!obs_scene_find_source(chScene, channelFxSceneName(ch).c_str())) {
		obs_scene_add(chScene, fx);
	}

	// The CH item in the mix scene.
	OBSSourceAutoRelease mix = mixSource();
	if (mix && !obs_scene_find_source(obs_scene_from_source(mix), channelSceneName(ch).c_str())) {
		obs_scene_add(obs_scene_from_source(mix), chSource);
	}

	// The assigned source, if the scene lost it (e.g. removed by hand).
	const std::string &uuid = state_.channels[(size_t)ch - 1].sourceUuid;
	if (!uuid.empty() && !loadedItem(ch)) {
		OBSSourceAutoRelease source = obs_get_source_by_uuid(uuid.c_str());
		if (source) {
			obs_sceneitem_t *item = obs_scene_add(obs_scene_from_source(fx), source);
			if (item) {
				applyPlacement(item, uuid);
			}
		}
	}
}

void ChannelManager::ensureLibrary()
{
	OBSSourceAutoRelease library = ensureScene(kLibrarySceneName);
	if (!library) {
		return;
	}
	// Forget library entries whose source was deleted, unless a channel
	// still points at them (the lane shows them as missing).
	std::erase_if(state_.library, [this](const std::string &uuid) {
		OBSSourceAutoRelease source = obs_get_source_by_uuid(uuid.c_str());
		if (source) {
			return false;
		}
		for (const Channel &c : state_.channels) {
			if (c.sourceUuid == uuid) {
				return false;
			}
		}
		return true;
	});
	for (const std::string &uuid : state_.library) {
		OBSSourceAutoRelease source = obs_get_source_by_uuid(uuid.c_str());
		if (source) {
			addToLibraryScene(source);
		}
	}
}

void ChannelManager::addToLibraryScene(obs_source_t *source)
{
	OBSSourceAutoRelease library = sceneSource(kLibrarySceneName);
	if (!library || !source || isScene(source)) {
		// Scenes keep themselves alive; nesting them here could recurse.
		return;
	}
	obs_scene_t *scene = obs_scene_from_source(library);
	for (obs_sceneitem_t *item : sceneItems(scene)) {
		if (obs_sceneitem_get_source(item) == source) {
			return;
		}
	}
	// Hidden: the library only holds references; it never renders them.
	obs_sceneitem_t *item = obs_scene_add(scene, source);
	if (item) {
		obs_sceneitem_set_visible(item, false);
	}
}

void ChannelManager::ensureMaster()
{
	OBSSourceAutoRelease mix = mixSource();
	if (!mix) {
		return;
	}
	OBSDataAutoRelease full = obs_data_create();
	obs_data_set_double(full, "opacity", state_.masterLevel);
	OBSSourceAutoRelease master = ensureFilter(mix, kMasterFilter, kColorFilterId, full, true);
	placeFilter(mix, master, 0, true);
}

void ChannelManager::applyHiddenChannels()
{
	// Channels beyond the count keep their scenes but leave the program.
	for (int ch = shownCount() + 1; ch <= (int)state_.channels.size(); ++ch) {
		if (obs_sceneitem_t *item = mixItem(ch)) {
			obs_sceneitem_set_visible(item, false);
		}
	}
}

void ChannelManager::watch()
{
	signals_.clear();
	auto connectSource = [this](obs_source_t *source, std::initializer_list<const char *> change,
				    std::initializer_list<const char *> structure) {
		if (!source) {
			return;
		}
		signal_handler_t *handler = obs_source_get_signal_handler(source);
		for (const char *signal : change) {
			signals_.emplace_back(handler, signal, &ChannelManager::onObsChange, this);
		}
		for (const char *signal : structure) {
			signals_.emplace_back(handler, signal, &ChannelManager::onObsStructure, this);
		}
	};

	for (int ch = 1; ch <= shownCount(); ++ch) {
		for (const char *name : {kKeyFilter, kColorFilter, kGridFilter, kDistortFilter, kOpacityFilter}) {
			OBSSourceAutoRelease f = filter(ch, name);
			// libobs emits "update" from obs_source_update, which is how
			// obs-midi-mg moves filters: MIDI shows up live in the dock.
			connectSource(f, {"update", "enable"}, {});
		}
		OBSSourceAutoRelease fx = sceneSource(channelFxSceneName(ch));
		connectSource(fx, {}, {"item_add", "item_remove", "filter_add", "filter_remove"});
		OBSSourceAutoRelease chSource = sceneSource(channelSceneName(ch));
		connectSource(chSource, {}, {"filter_add", "filter_remove", "rename"});
		OBSSourceAutoRelease loaded = loadedSource(ch);
		connectSource(loaded, {"media_play", "media_pause", "media_restart", "media_stopped", "media_ended"},
			      {"rename"});
	}

	OBSSourceAutoRelease mix = mixSource();
	connectSource(mix, {"item_visible"}, {"item_add", "item_remove", "reorder", "filter_add", "filter_remove",
					      "reorder_filters"});
	if (mix) {
		obs_source_enum_filters(
			mix,
			[](obs_source_t *, obs_source_t *f, void *param) {
				auto *self = static_cast<ChannelManager *>(param);
				signal_handler_t *handler = obs_source_get_signal_handler(f);
				self->signals_.emplace_back(handler, "update", &ChannelManager::onObsChange, self);
				self->signals_.emplace_back(handler, "enable", &ChannelManager::onObsChange, self);
			},
			this);
	}

	// Sources appearing, disappearing or being renamed change the library.
	signal_handler_t *global = obs_get_signal_handler();
	for (const char *signal : {"source_create", "source_destroy", "source_rename"}) {
		signals_.emplace_back(global, signal, &ChannelManager::onObsStructure, this);
	}
}

void ChannelManager::onObsChange(void *data, calldata_t *)
{
	static_cast<ChannelManager *>(data)->queueRefresh(false);
}

void ChannelManager::onObsStructure(void *data, calldata_t *)
{
	static_cast<ChannelManager *>(data)->queueRefresh(true);
}

void ChannelManager::queueRefresh(bool structure)
{
	// Any thread. Coalesces bursts (a fader sweep is dozens of updates)
	// into one refresh on the UI thread.
	if (structure) {
		structureQueued_ = true;
	}
	if (refreshQueued_.exchange(true)) {
		return;
	}
	const unsigned generation = generation_;
	QMetaObject::invokeMethod(
		this,
		[this, generation] {
			refreshQueued_ = false;
			if (generation != generation_) {
				return;
			}
			if (structureQueued_.exchange(false)) {
				watch();
				emit structureChanged();
			}
			if (!masterTimer_->isActive() && !blackout_) {
				OBSSourceAutoRelease mix = mixSource();
				OBSSourceAutoRelease master =
					mix ? obs_source_get_filter_by_name(mix, kMasterFilter) : nullptr;
				const double level = settingDouble(master, "opacity", state_.masterLevel);
				if (level != state_.masterLevel) {
					state_.masterLevel = level;
					edited();
				}
			}
			emit controlsChanged();
			emit masterChanged();
		},
		Qt::QueuedConnection);
}

// --- Lookup ------------------------------------------------------------------

OBSSourceAutoRelease ChannelManager::sceneSource(const std::string &name) const
{
	OBSSourceAutoRelease source = obs_get_source_by_name(name.c_str());
	return isScene(source) ? std::move(source) : nullptr;
}

OBSSourceAutoRelease ChannelManager::mixSource() const
{
	return sceneSource(state_.settings.mixScene);
}

OBSSourceAutoRelease ChannelManager::filter(int ch, const char *name) const
{
	const bool onChannel = strcmp(name, kOpacityFilter) == 0;
	OBSSourceAutoRelease scene = sceneSource(onChannel ? channelSceneName(ch) : channelFxSceneName(ch));
	return scene ? obs_source_get_filter_by_name(scene, name) : nullptr;
}

// The Chroma Key filter, only when it really is one: a filter of another type
// under the same name is left alone.
OBSSourceAutoRelease ChannelManager::keyFilter(int ch) const
{
	OBSSourceAutoRelease f = filter(ch, kKeyFilter);
	if (f && strcmp(obs_source_get_unversioned_id(f), "chroma_key_filter") != 0) {
		return nullptr;
	}
	return f;
}

obs_sceneitem_t *ChannelManager::mixItem(int ch) const
{
	OBSSourceAutoRelease mix = mixSource();
	return mix ? obs_scene_find_source(obs_scene_from_source(mix), channelSceneName(ch).c_str()) : nullptr;
}

obs_sceneitem_t *ChannelManager::loadedItem(int ch) const
{
	if (ch < 1 || ch > (int)state_.channels.size()) {
		return nullptr;
	}
	const std::string &uuid = state_.channels[(size_t)ch - 1].sourceUuid;
	OBSSourceAutoRelease fx = sceneSource(channelFxSceneName(ch));
	if (uuid.empty() || !fx) {
		return nullptr;
	}
	// The topmost item of the source, preferring visible ones. During a
	// crossfade the outgoing item is skipped; the incoming one is above it.
	auto pending = pendingSwaps_.find(ch);
	const int64_t outgoing = pending != pendingSwaps_.end() ? pending->second.outgoingItem : -1;
	obs_sceneitem_t *visible = nullptr;
	obs_sceneitem_t *any = nullptr;
	for (obs_sceneitem_t *item : sceneItems(obs_scene_from_source(fx))) {
		if (uuidOf(obs_sceneitem_get_source(item)) != uuid || obs_sceneitem_get_id(item) == outgoing) {
			continue;
		}
		any = item;
		if (obs_sceneitem_visible(item)) {
			visible = item;
		}
	}
	return visible ? visible : any;
}

OBSSourceAutoRelease ChannelManager::loadedSource(int ch) const
{
	if (ch < 1 || ch > (int)state_.channels.size() || state_.channels[(size_t)ch - 1].sourceUuid.empty()) {
		return nullptr;
	}
	return obs_get_source_by_uuid(state_.channels[(size_t)ch - 1].sourceUuid.c_str());
}

OBSSource ChannelManager::previewSource(int ch) const
{
	OBSSourceAutoRelease fx = sceneSource(channelFxSceneName(ch));
	return fx.Get();
}

OBSSource ChannelManager::keySampleSource(int ch) const
{
	OBSSourceAutoRelease source = loadedSource(ch);
	return source.Get();
}

void ChannelManager::updateFilter(obs_source_t *f, const char *key, double value, bool integer)
{
	if (!f) {
		return;
	}
	OBSDataAutoRelease changes = obs_data_create();
	if (integer) {
		obs_data_set_int(changes, key, (long long)std::lround(value));
	} else {
		obs_data_set_double(changes, key, value);
	}
	obs_source_update(f, changes);
}

// --- Canvas and placement ----------------------------------------------------

QSize ChannelManager::canvasSize() const
{
	obs_video_info ovi;
	if (obs_get_video_info(&ovi) && ovi.base_width && ovi.base_height) {
		return QSize((int)ovi.base_width, (int)ovi.base_height);
	}
	return {};
}

CanvasSize ChannelManager::canvas() const
{
	const QSize size = canvasSize();
	return {(double)size.width(), (double)size.height()};
}

void ChannelManager::checkCanvas()
{
	const QSize size = canvasSize();
	if (size.isEmpty() || size == lastCanvas_) {
		return;
	}
	lastCanvas_ = size;
	if (state_.configured) {
		refitAll();
	}
	emit canvasChanged(size);
}

void ChannelManager::refitAll()
{
	// libobs already keeps free placements relative to the canvas; fit
	// modes need their bounds re-applied to cover the new canvas.
	for (int ch = 1; ch <= shownCount(); ++ch) {
		obs_sceneitem_t *item = loadedItem(ch);
		const auto placement = recallPlacement(state_, state_.channels[(size_t)ch - 1].sourceUuid);
		if (item && placement && placement->fit != FitMode::Free) {
			setItemTransform(item, fitTransform(placement->fit, canvas(), itemTransform(item)));
		}
	}
}

void ChannelManager::capturePlacement(int ch)
{
	obs_sceneitem_t *item = loadedItem(ch);
	if (!item) {
		return;
	}
	const std::string &uuid = state_.channels[(size_t)ch - 1].sourceUuid;
	const PixelTransform t = itemTransform(item);
	// A fit mode survives only while the item still has its transform;
	// once moved by hand, the placement is free.
	FitMode fit = FitMode::Free;
	if (auto stored = recallPlacement(state_, uuid); stored && stored->fit != FitMode::Free &&
							   sameFit(t, fitTransform(stored->fit, canvas(), t))) {
		fit = stored->fit;
	}
	rememberPlacement(state_, uuid, placementFromPixels(t, canvas(), fit));
}

void ChannelManager::applyPlacement(obs_sceneitem_t *item, const std::string &uuid)
{
	SourcePlacement fallback;
	fallback.fit = state_.settings.defaultFit;
	const SourcePlacement placement = recallPlacement(state_, uuid).value_or(fallback);
	setItemTransform(item, placementToPixels(placement, canvas()));
}

// --- Setup -------------------------------------------------------------------

bool ChannelManager::setUpFromExisting(QString *report)
{
	QStringList lines;
	OBSSourceAutoRelease mix = mixSource();
	if (!mix) {
		*report = QString("The mix scene \"%1\" does not exist. Set it in the mixer settings.")
				  .arg(QString::fromStdString(state_.settings.mixScene));
		return false;
	}
	if (state_.configured) {
		*report = "This collection is already set up.";
		return false;
	}

	// 1. Back up the collection file before changing anything.
	char *profilePath = obs_frontend_get_current_profile_path();
	const char *file = config_get_string(obs_frontend_get_user_config(), "Basic", "SceneCollectionFile");
	QString collection;
	if (profilePath && file) {
		// <config>/basic/profiles/<profile> -> <config>/basic/scenes/<file>
		QDir scenes(QString::fromUtf8(profilePath));
		scenes.cdUp();
		scenes.cdUp();
		QString name = QString::fromUtf8(file);
		if (!name.endsWith(".json")) {
			name += ".json";
		}
		collection = scenes.filePath("scenes/" + name);
	}
	bfree(profilePath);
	if (collection.isEmpty() || !QFile::exists(collection)) {
		*report = "Could not find the scene collection file to back up; nothing was changed.";
		return false;
	}
	const QString stamp = QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss");
	// Not ".json": OBS lists every .json file in the scenes folder as a
	// scene collection. Rename the backup to .json to restore it.
	const QString backup = collection + ".before-vj-mixer-" + stamp + ".bak";
	if (!QFile::copy(collection, backup)) {
		*report = "Could not write the backup " + backup + "; nothing was changed.";
		return false;
	}
	lines << "Backed up the collection (as last saved) to " + QDir::toNativeSeparators(backup);
	blog(LOG_INFO, "[vj-mixer] collection backed up to %s", backup.toUtf8().constData());

	// 2. Seed channels from "N - " prefixes.
	obs_scene_t *mixScene = obs_scene_from_source(mix);
	const std::vector<obs_sceneitem_t *> mixItems = sceneItems(mixScene);
	std::vector<SeedCandidate> candidates;
	std::map<std::string, obs_sceneitem_t *> mixItemOf; // topmost item per source
	for (size_t i = 0; i < mixItems.size(); ++i) {
		mixItemOf[uuidOf(obs_sceneitem_get_source(mixItems[i]))] = mixItems[i];
	}
	obs_enum_sources(
		[](void *param, obs_source_t *source) {
			auto *list = static_cast<std::vector<SeedCandidate> *>(param);
			if (obs_source_get_output_flags(source) & OBS_SOURCE_VIDEO) {
				SeedCandidate c;
				c.uuid = uuidOf(source);
				c.name = obs_source_get_name(source);
				list->push_back(c);
			}
			return true;
		},
		&candidates);
	for (SeedCandidate &c : candidates) {
		auto it = mixItemOf.find(c.uuid);
		if (it != mixItemOf.end()) {
			c.inMix = true;
			c.visibleInMix = obs_sceneitem_visible(it->second);
			c.mixOrder = (int)(std::find(mixItems.begin(), mixItems.end(), it->second) - mixItems.begin());
		}
	}
	setChannelCount(state_, state_.settings.channelCount);
	const std::vector<std::string> seeds = seedFromPrefixes(candidates, shownCount());

	// 3. Remember where every raw source sat in the mix, and move it into
	// the library.
	const CanvasSize size = canvas();
	std::vector<obs_sceneitem_t *> rawItems;
	for (obs_sceneitem_t *item : mixItems) {
		obs_source_t *source = obs_sceneitem_get_source(item);
		if (obs_source_get_type(source) != OBS_SOURCE_TYPE_INPUT) {
			continue; // nested scenes and groups are overlays: left alone
		}
		rawItems.push_back(item);
		const std::string uuid = uuidOf(source);
		pm::addToLibrary(state_, uuid);
		rememberPlacement(state_, uuid, placementFromPixels(itemTransform(item), size, FitMode::Free));
	}
	for (const std::string &uuid : seeds) {
		pm::addToLibrary(state_, uuid);
	}

	// 4. Create the channels and load the seeds.
	state_.configured = true;
	for (size_t i = 0; i < seeds.size(); ++i) {
		state_.channels[i].sourceUuid = seeds[i];
	}
	ensureStructure();

	// Faders and knobs used to drive each prefixed source's own filters;
	// the channel owns those values now. Carry the seeded source's current
	// values over, so the program looks the same, and reset them on every
	// prefixed source so none stays stuck faded out.
	lines << "Channel fader and hue values carried over from the sources:";
	for (int ch = 1; ch <= shownCount(); ++ch) {
		const std::string &uuid = state_.channels[(size_t)ch - 1].sourceUuid;
		OBSSourceAutoRelease source = uuid.empty() ? nullptr : obs_get_source_by_uuid(uuid.c_str());
		if (!source) {
			lines << QString("  CH %1: empty").arg(ch);
			continue;
		}
		double opacity = 1.0, hue = 0.0;
		takeSourceLevels(source, opacity, hue, lines);
		OBSSourceAutoRelease color = filter(ch, kColorFilter);
		OBSSourceAutoRelease fader = filter(ch, kOpacityFilter);
		updateFilter(color, "hue_shift", hue);
		updateFilter(fader, "opacity", opacity);
		lines << QString("  CH %1: %2 (opacity %3, hue %4)")
				 .arg(ch)
				 .arg(obs_source_get_name(source))
				 .arg(opacity, 0, 'f', 2)
				 .arg(hue, 0, 'f', 1);

		// The CH item takes over the raw item's visibility and blending.
		auto it = mixItemOf.find(uuid);
		if (obs_sceneitem_t *chItem = mixItem(ch); chItem && it != mixItemOf.end()) {
			obs_sceneitem_set_visible(chItem, obs_sceneitem_visible(it->second));
			obs_sceneitem_set_blending_mode(chItem, obs_sceneitem_get_blending_mode(it->second));
		}
	}
	for (const SeedCandidate &c : candidates) {
		if (channelPrefix(c.name) > 0 && std::find(seeds.begin(), seeds.end(), c.uuid) == seeds.end()) {
			OBSSourceAutoRelease source = obs_get_source_by_uuid(c.uuid.c_str());
			double opacity = 1.0, hue = 0.0;
			if (source) {
				takeSourceLevels(source, opacity, hue, lines);
			}
		}
	}

	// 5. Replace the raw items with the channel items, stacked as the
	// seeded sources were (so the program is unchanged), empty channels
	// at the bottom.
	for (obs_sceneitem_t *item : rawItems) {
		obs_sceneitem_remove(item);
	}
	std::vector<std::pair<int, int>> order; // (original position, channel)
	for (int ch = 1; ch <= shownCount(); ++ch) {
		auto it = mixItemOf.find(state_.channels[(size_t)ch - 1].sourceUuid);
		const int position =
			it != mixItemOf.end()
				? (int)(std::find(mixItems.begin(), mixItems.end(), it->second) - mixItems.begin())
				: -kMaxChannels + ch;
		order.emplace_back(position, ch);
	}
	std::sort(order.begin(), order.end());
	for (size_t i = 0; i < order.size(); ++i) {
		if (obs_sceneitem_t *item = mixItem(order[i].second)) {
			obs_sceneitem_set_order_position(item, (int)i);
		}
	}
	lines << QString("Moved %1 source(s) from \"%2\" into \"%3\".")
			 .arg(rawItems.size())
			 .arg(QString::fromStdString(state_.settings.mixScene))
			 .arg(kLibrarySceneName);

	watch();
	edited();
	emit structureChanged();
	emit controlsChanged();
	*report = lines.join('\n');
	return true;
}

bool ChannelManager::createChannels(QString *report)
{
	if (!mixSource()) {
		*report = QString("The mix scene \"%1\" does not exist. Set it in the mixer settings.")
				  .arg(QString::fromStdString(state_.settings.mixScene));
		return false;
	}
	state_.configured = true;
	setChannelCount(state_, state_.settings.channelCount);
	ensureStructure();
	watch();
	edited();
	emit structureChanged();
	*report = QString("Created %1 empty channels.").arg(shownCount());
	return true;
}

// --- Channels ----------------------------------------------------------------

int ChannelManager::shownCount() const
{
	return std::min((int)state_.channels.size(), state_.settings.channelCount);
}

std::vector<int> ChannelManager::laneOrder() const
{
	std::vector<int> order;
	std::vector<bool> seen((size_t)shownCount() + 1, false);
	OBSSourceAutoRelease mix = mixSource();
	if (mix) {
		for (obs_sceneitem_t *item : sceneItems(obs_scene_from_source(mix))) {
			const char *name = obs_source_get_name(obs_sceneitem_get_source(item));
			for (int ch = 1; ch <= shownCount(); ++ch) {
				if (!seen[(size_t)ch] && channelSceneName(ch) == name) {
					order.push_back(ch);
					seen[(size_t)ch] = true;
				}
			}
		}
	}
	for (int ch = 1; ch <= shownCount(); ++ch) {
		if (!seen[(size_t)ch]) {
			order.push_back(ch);
		}
	}
	return order;
}

ChannelControls ChannelManager::controls(int ch) const
{
	ChannelControls c;
	c.number = ch;
	if (ch < 1 || ch > (int)state_.channels.size()) {
		return c;
	}
	const Channel &channel = state_.channels[(size_t)ch - 1];
	c.sourceUuid = channel.sourceUuid;
	c.transitionIsDefault = channel.transitionMs < 0;
	c.transitionMs = c.transitionIsDefault ? state_.settings.transitionMs : channel.transitionMs;
	if (auto placement = recallPlacement(state_, channel.sourceUuid)) {
		c.fit = placement->fit;
	}

	OBSSourceAutoRelease fx = sceneSource(channelFxSceneName(ch));
	OBSSourceAutoRelease chSource = sceneSource(channelSceneName(ch));
	c.exists = fx && chSource;

	OBSSourceAutoRelease source = loadedSource(ch);
	if (source) {
		c.sourceName = QString::fromUtf8(obs_source_get_name(source));
		if (obs_source_get_output_flags(source) & OBS_SOURCE_CONTROLLABLE_MEDIA) {
			c.media = true;
			c.mediaState = obs_source_media_get_state(source);
		}
		if (strcmp(obs_source_get_unversioned_id(source), "ffmpeg_source") == 0) {
			c.hasSpeed = true;
			c.speed = settingDouble(source, "speed_percent", 100.0);
		}
	} else if (!channel.sourceUuid.empty()) {
		c.sourceMissing = true;
	}

	OBSSourceAutoRelease opacity = filter(ch, kOpacityFilter);
	c.opacity = settingDouble(opacity, "opacity", 1.0);
	OBSSourceAutoRelease color = filter(ch, kColorFilter);
	c.hue = settingDouble(color, "hue_shift", 0.0);

	const bool shaders = shaderFilterAvailable();
	OBSSourceAutoRelease grid = filter(ch, kGridFilter);
	c.gridAvailable = shaders && grid;
	if (grid) {
		c.gridEnabled = obs_source_enabled(grid);
		c.gridWidth = (int)settingDouble(grid, "gridWidth", 2);
		c.gridHeight = (int)settingDouble(grid, "gridHeight", 2);
	}
	OBSSourceAutoRelease distort = filter(ch, kDistortFilter);
	c.distortAvailable = shaders && distort;
	if (distort) {
		c.distortEnabled = obs_source_enabled(distort);
		c.distortAmount = settingDouble(distort, "threshold", 0.0);
	}
	OBSSourceAutoRelease key = keyFilter(ch);
	c.keyAvailable = key;
	if (c.keyAvailable) {
		c.keyEnabled = obs_source_enabled(key);
		OBSDataAutoRelease settings = obs_source_get_settings(key);
		c.keyColorType = obs_data_get_string(settings, "key_color_type");
		c.keyColor = keyPresetColor(c.keyColorType.c_str(), (uint32_t)obs_data_get_int(settings, "key_color"));
		c.keySimilarity = (int)obs_data_get_int(settings, "similarity");
		c.keySmoothness = (int)obs_data_get_int(settings, "smoothness");
		c.keySpill = (int)obs_data_get_int(settings, "spill");
	}

	if (obs_sceneitem_t *item = mixItem(ch)) {
		c.inMix = true;
		c.visible = obs_sceneitem_visible(item);
		c.blend = blendName(obs_sceneitem_get_blending_mode(item));
	}
	return c;
}

void ChannelManager::assign(int ch, const std::string &uuid)
{
	if (!state_.configured || ch < 1 || ch > shownCount()) {
		return;
	}
	finishPendingSwap(ch);
	if (state_.channels[(size_t)ch - 1].sourceUuid == uuid && (uuid.empty() || loadedItem(ch))) {
		return;
	}
	OBSSourceAutoRelease fx = sceneSource(channelFxSceneName(ch));
	if (!fx) {
		ensureChannel(ch);
		fx = sceneSource(channelFxSceneName(ch));
		if (!fx) {
			return;
		}
	}
	obs_scene_t *scene = obs_scene_from_source(fx);

	// Save the outgoing source's transform before it leaves.
	capturePlacement(ch);
	obs_sceneitem_t *outgoing = loadedItem(ch);

	OBSSourceAutoRelease source = uuid.empty() ? nullptr : obs_get_source_by_uuid(uuid.c_str());
	if (!uuid.empty() && !source) {
		return;
	}
	pm::assign(state_, ch, uuid);
	if (source) {
		addToLibraryScene(source);
	}

	const Channel &channel = state_.channels[(size_t)ch - 1];
	const int ms = channel.transitionMs < 0 ? state_.settings.transitionMs : channel.transitionMs;
	auto fade = [ms](obs_sceneitem_t *item, bool show) {
		OBSSourceAutoRelease transition = obs_source_create_private("fade_transition", "VJ Mixer fade", nullptr);
		obs_sceneitem_set_transition(item, show, transition);
		obs_sceneitem_set_transition_duration(item, show, (uint32_t)ms);
	};

	if (source) {
		// Add hidden in one atomic step, so no frame shows it before its
		// placement and fade are set.
		struct Add {
			obs_source_t *source;
			obs_sceneitem_t *item;
			bool hidden;
		} add{source, nullptr, ms > 0};
		obs_scene_atomic_update(
			scene,
			[](void *param, obs_scene_t *s) {
				auto *a = static_cast<Add *>(param);
				a->item = obs_scene_add(s, a->source);
				if (a->item && a->hidden) {
					obs_sceneitem_set_visible(a->item, false);
				}
			},
			&add);
		if (!add.item) {
			// obs_scene_add refuses sources that would nest recursively.
			pm::assign(state_, ch, {});
			blog(LOG_WARNING, "[vj-mixer] could not load \"%s\" into CH %d", obs_source_get_name(source),
			     ch);
		} else {
			applyPlacement(add.item, uuid);
			if (ms > 0) {
				// Above the outgoing item, fading in.
				fade(add.item, true);
				obs_sceneitem_set_visible(add.item, true);
			}
		}
	}

	if (outgoing) {
		if (ms > 0) {
			fade(outgoing, false);
			obs_sceneitem_set_visible(outgoing, false);
			PendingSwap swap;
			swap.outgoingItem = obs_sceneitem_get_id(outgoing);
			swap.timer = new QTimer(this);
			swap.timer->setSingleShot(true);
			connect(swap.timer, &QTimer::timeout, this, [this, ch] { finishPendingSwap(ch); });
			swap.timer->start(ms + 100);
			pendingSwaps_[ch] = swap;
		} else {
			obs_sceneitem_remove(outgoing);
		}
	}

	watch(); // the loaded source's media signals
	edited();
	emit structureChanged();
	emit controlsChanged();
}

void ChannelManager::finishPendingSwap(int ch)
{
	auto it = pendingSwaps_.find(ch);
	if (it == pendingSwaps_.end()) {
		return;
	}
	const int64_t id = it->second.outgoingItem;
	it->second.timer->deleteLater();
	pendingSwaps_.erase(it);
	OBSSourceAutoRelease fx = sceneSource(channelFxSceneName(ch));
	if (fx) {
		if (obs_sceneitem_t *item = obs_scene_find_sceneitem_by_id(obs_scene_from_source(fx), id)) {
			obs_sceneitem_remove(item);
		}
	}
}

void ChannelManager::clearChannel(int ch)
{
	assign(ch, {});
}

void ChannelManager::setOpacity(int ch, double opacity)
{
	OBSSourceAutoRelease f = filter(ch, kOpacityFilter);
	updateFilter(f, "opacity", std::clamp(opacity, 0.0, 1.0));
}

void ChannelManager::setVisible(int ch, bool visible)
{
	if (obs_sceneitem_t *item = mixItem(ch)) {
		obs_sceneitem_set_visible(item, visible);
	}
}

void ChannelManager::setHue(int ch, double hue)
{
	OBSSourceAutoRelease f = filter(ch, kColorFilter);
	updateFilter(f, "hue_shift", std::clamp(hue, -180.0, 180.0));
}

void ChannelManager::setGridEnabled(int ch, bool enabled)
{
	OBSSourceAutoRelease f = filter(ch, kGridFilter);
	if (f) {
		obs_source_set_enabled(f, enabled);
	}
}

void ChannelManager::setGridSize(int ch, int width, int height)
{
	OBSSourceAutoRelease f = filter(ch, kGridFilter);
	if (!f) {
		return;
	}
	OBSDataAutoRelease changes = obs_data_create();
	obs_data_set_int(changes, "gridWidth", std::clamp(width, 1, 32));
	obs_data_set_int(changes, "gridHeight", std::clamp(height, 1, 32));
	obs_source_update(f, changes);
}

void ChannelManager::setDistortEnabled(int ch, bool enabled)
{
	OBSSourceAutoRelease f = filter(ch, kDistortFilter);
	if (f) {
		obs_source_set_enabled(f, enabled);
	}
}

void ChannelManager::setDistortAmount(int ch, double amount)
{
	OBSSourceAutoRelease f = filter(ch, kDistortFilter);
	updateFilter(f, "threshold", std::clamp(amount, 0.0, 100.0));
}

void ChannelManager::setKeyEnabled(int ch, bool enabled)
{
	OBSSourceAutoRelease f = keyFilter(ch);
	if (f) {
		obs_source_set_enabled(f, enabled);
	}
}

void ChannelManager::setKeyPreset(int ch, const std::string &type)
{
	OBSSourceAutoRelease f = keyFilter(ch);
	if (!f) {
		return;
	}
	OBSDataAutoRelease changes = obs_data_create();
	obs_data_set_string(changes, "key_color_type", type.c_str());
	obs_source_update(f, changes);
}

void ChannelManager::setKeyColor(int ch, uint32_t color)
{
	OBSSourceAutoRelease f = keyFilter(ch);
	if (!f) {
		return;
	}
	OBSDataAutoRelease changes = obs_data_create();
	obs_data_set_string(changes, "key_color_type", "custom");
	obs_data_set_int(changes, "key_color", 0xFF000000 | (color & 0xFFFFFF));
	obs_source_update(f, changes);
}

void ChannelManager::setKeySimilarity(int ch, int value)
{
	OBSSourceAutoRelease f = keyFilter(ch);
	updateFilter(f, "similarity", std::clamp(value, 1, 1000), true);
}

void ChannelManager::setKeySmoothness(int ch, int value)
{
	OBSSourceAutoRelease f = keyFilter(ch);
	updateFilter(f, "smoothness", std::clamp(value, 1, 1000), true);
}

void ChannelManager::setKeySpill(int ch, int value)
{
	OBSSourceAutoRelease f = keyFilter(ch);
	updateFilter(f, "spill", std::clamp(value, 1, 1000), true);
}

void ChannelManager::setBlend(int ch, const std::string &blend)
{
	if (obs_sceneitem_t *item = mixItem(ch)) {
		obs_sceneitem_set_blending_mode(item, blendType(blend));
		emit controlsChanged();
	}
}

void ChannelManager::setTransitionMs(int ch, int ms)
{
	if (ch < 1 || ch > (int)state_.channels.size()) {
		return;
	}
	state_.channels[(size_t)ch - 1].transitionMs = std::max(-1, ms);
	edited();
	emit controlsChanged();
}

void ChannelManager::cycleFit(int ch)
{
	switch (controls(ch).fit) {
	case FitMode::Fit:
		setFit(ch, FitMode::Fill);
		break;
	case FitMode::Fill:
		setFit(ch, FitMode::Stretch);
		break;
	default:
		setFit(ch, FitMode::Fit);
		break;
	}
}

void ChannelManager::resetPlacement(int ch)
{
	obs_sceneitem_t *item = loadedItem(ch);
	if (!item) {
		return;
	}
	const FitMode fit = state_.settings.defaultFit;
	const PixelTransform t = fitTransform(fit, canvas(), PixelTransform{}); // no crop
	setItemTransform(item, t);
	rememberPlacement(state_, state_.channels[(size_t)ch - 1].sourceUuid, placementFromPixels(t, canvas(), fit));
	edited();
	emit controlsChanged();
}

void ChannelManager::stepSource(int ch, int direction)
{
	const std::vector<OBSSource> sources = librarySources();
	if (sources.empty() || ch < 1 || ch > shownCount()) {
		return;
	}
	const std::string &current = state_.channels[(size_t)ch - 1].sourceUuid;
	int index = -1;
	for (size_t i = 0; i < sources.size(); ++i) {
		if (current == obs_source_get_uuid(sources[i])) {
			index = (int)i;
		}
	}
	const int count = (int)sources.size();
	const int next = index < 0 ? (direction > 0 ? 0 : count - 1) : ((index + direction) % count + count) % count;
	assign(ch, obs_source_get_uuid(sources[(size_t)next]));
}

void ChannelManager::setFit(int ch, FitMode fit)
{
	obs_sceneitem_t *item = loadedItem(ch);
	if (!item) {
		return;
	}
	const std::string &uuid = state_.channels[(size_t)ch - 1].sourceUuid;
	const PixelTransform t = fitTransform(fit, canvas(), itemTransform(item));
	if (fit != FitMode::Free) {
		setItemTransform(item, t);
	}
	rememberPlacement(state_, uuid, placementFromPixels(itemTransform(item), canvas(), fit));
	edited();
	emit controlsChanged();
}

void ChannelManager::openChannelFilters(int ch)
{
	OBSSourceAutoRelease fx = sceneSource(channelFxSceneName(ch));
	if (fx) {
		obs_frontend_open_source_filters(fx);
	}
}

void ChannelManager::openSourceFilters(int ch)
{
	OBSSourceAutoRelease source = loadedSource(ch);
	if (source) {
		obs_frontend_open_source_filters(source);
	}
}

void ChannelManager::mediaPlayPause(int ch)
{
	OBSSourceAutoRelease source = loadedSource(ch);
	if (!source) {
		return;
	}
	const obs_media_state s = obs_source_media_get_state(source);
	if (s == OBS_MEDIA_STATE_STOPPED || s == OBS_MEDIA_STATE_ENDED) {
		obs_source_media_restart(source);
	} else {
		obs_source_media_play_pause(source, s == OBS_MEDIA_STATE_PLAYING);
	}
}

void ChannelManager::mediaRestart(int ch)
{
	OBSSourceAutoRelease source = loadedSource(ch);
	if (source) {
		obs_source_media_restart(source);
	}
}

void ChannelManager::mediaPrevious(int ch)
{
	OBSSourceAutoRelease source = loadedSource(ch);
	if (source) {
		obs_source_media_previous(source);
	}
}

void ChannelManager::mediaNext(int ch)
{
	OBSSourceAutoRelease source = loadedSource(ch);
	if (source) {
		obs_source_media_next(source);
	}
}

void ChannelManager::setSpeed(int ch, double percent)
{
	OBSSourceAutoRelease source = loadedSource(ch);
	if (source) {
		OBSDataAutoRelease changes = obs_data_create();
		obs_data_set_int(changes, "speed_percent", std::clamp((int)std::lround(percent), 1, 200));
		obs_source_update(source, changes);
	}
}

// --- Library -----------------------------------------------------------------

namespace {

void sortByName(std::vector<OBSSource> &sources)
{
	std::sort(sources.begin(), sources.end(), [](const OBSSource &a, const OBSSource &b) {
		return QString::localeAwareCompare(obs_source_get_name(a), obs_source_get_name(b)) < 0;
	});
}

struct UseSearch {
	obs_source_t *source;
	bool used = false;
};

bool findInScene(obs_scene_t *, obs_sceneitem_t *item, void *param)
{
	auto *search = static_cast<UseSearch *>(param);
	if (obs_sceneitem_get_source(item) == search->source) {
		search->used = true;
	}
	return !search->used;
}

} // namespace

bool ChannelManager::ownScene(const std::string &name) const
{
	if (name == kLibrarySceneName || name == state_.settings.mixScene) {
		return true;
	}
	for (int ch = 1; ch <= (int)state_.channels.size(); ++ch) {
		if (name == channelSceneName(ch) || name == channelFxSceneName(ch)) {
			return true;
		}
	}
	return false;
}

std::vector<OBSSource> ChannelManager::librarySources() const
{
	std::vector<OBSSource> sources;
	for (const std::string &uuid : state_.library) {
		OBSSourceAutoRelease source = obs_get_source_by_uuid(uuid.c_str());
		if (source) {
			sources.emplace_back(source.Get());
		}
	}
	sortByName(sources);
	return sources;
}

std::vector<OBSSource> ChannelManager::addableSources() const
{
	std::vector<OBSSource> sources;
	obs_enum_sources(
		[](void *param, obs_source_t *source) {
			if (obs_source_get_output_flags(source) & OBS_SOURCE_VIDEO) {
				static_cast<std::vector<OBSSource> *>(param)->emplace_back(source);
			}
			return true;
		},
		&sources);
	obs_enum_scenes(
		[](void *param, obs_source_t *source) {
			if (!obs_source_is_group(source)) {
				static_cast<std::vector<OBSSource> *>(param)->emplace_back(source);
			}
			return true;
		},
		&sources);
	std::erase_if(sources, [this](const OBSSource &source) {
		return inLibrary(obs_source_get_uuid(source)) ||
		       (isScene(source) && ownScene(obs_source_get_name(source)));
	});
	sortByName(sources);
	return sources;
}

bool ChannelManager::inLibrary(const std::string &uuid) const
{
	return std::find(state_.library.begin(), state_.library.end(), uuid) != state_.library.end();
}

void ChannelManager::addToLibrary(obs_source_t *source)
{
	if (!state_.configured || !source || (isScene(source) && ownScene(obs_source_get_name(source)))) {
		return;
	}
	const std::string uuid = uuidOf(source);
	if (!inLibrary(uuid)) {
		// New to the library: start at the full output, not wherever it
		// sat before it was removed.
		state_.placements.erase(uuid);
	}
	pm::addToLibrary(state_, uuid);
	addToLibraryScene(source);
	edited();
	emit structureChanged();
}

std::string ChannelManager::uniqueSourceName(const std::string &base)
{
	std::string name = base;
	for (int n = 2;; ++n) {
		OBSSourceAutoRelease existing = obs_get_source_by_name(name.c_str());
		if (!existing) {
			return name;
		}
		name = base + " " + std::to_string(n);
	}
}

OBSSource ChannelManager::createSource(const char *type, const std::string &name)
{
	if (!state_.configured) {
		return nullptr;
	}
	OBSSourceAutoRelease source = obs_source_create(type, uniqueSourceName(name).c_str(), nullptr, nullptr);
	if (!source) {
		return nullptr;
	}
	// The library scene holds the only reference once ours is released.
	addToLibrary(source);
	obs_frontend_open_source_properties(source);
	return source.Get();
}

ChannelManager::LibraryRemoval ChannelManager::checkRemoval(const std::string &uuid) const
{
	LibraryRemoval removal;
	for (int ch = 1; ch <= (int)state_.channels.size(); ++ch) {
		if (state_.channels[(size_t)ch - 1].sourceUuid == uuid) {
			removal.loadedIn.push_back(ch);
		}
	}
	OBSSourceAutoRelease source = obs_get_source_by_uuid(uuid.c_str());
	if (!source || isScene(source)) {
		return removal; // the frontend keeps scenes alive
	}

	// Used in any scene or group besides the library? Otherwise removing
	// its library item drops the last reference and OBS deletes it.
	UseSearch search{source};
	obs_enum_scenes(
		[](void *param, obs_source_t *scene) {
			auto *s = static_cast<UseSearch *>(param);
			if (strcmp(obs_source_get_name(scene), kLibrarySceneName) != 0) {
				obs_scene_t *items = obs_scene_from_source(scene);
				obs_scene_enum_items(items ? items : obs_group_from_source(scene), findInScene, s);
			}
			return !s->used;
		},
		&search);
	if (!search.used) {
		obs_enum_sources(
			[](void *param, obs_source_t *group) {
				auto *s = static_cast<UseSearch *>(param);
				if (obs_source_is_group(group)) {
					obs_scene_enum_items(obs_group_from_source(group), findInScene, s);
				}
				return !s->used;
			},
			&search);
	}
	removal.deletesSource = !search.used;
	return removal;
}

bool ChannelManager::removeFromLibrary(const std::string &uuid)
{
	if (!checkRemoval(uuid).loadedIn.empty()) {
		return false;
	}
	pm::removeFromLibrary(state_, uuid);
	OBSSourceAutoRelease library = sceneSource(kLibrarySceneName);
	if (library) {
		for (obs_sceneitem_t *item : sceneItems(obs_scene_from_source(library))) {
			if (uuidOf(obs_sceneitem_get_source(item)) == uuid) {
				obs_sceneitem_remove(item);
			}
		}
	}
	edited();
	emit structureChanged();
	return true;
}

bool ChannelManager::renameSource(const std::string &uuid, const std::string &name, QString *error)
{
	OBSSourceAutoRelease source = obs_get_source_by_uuid(uuid.c_str());
	if (!source || name.empty()) {
		return false;
	}
	if (name == obs_source_get_name(source)) {
		return true;
	}
	OBSSourceAutoRelease existing = obs_get_source_by_name(name.c_str());
	if (existing) {
		*error = QString("A source named \"%1\" already exists.").arg(QString::fromStdString(name));
		return false;
	}
	obs_source_set_name(source, name.c_str());
	return true;
}

void ChannelManager::openSourceProperties(const std::string &uuid)
{
	OBSSourceAutoRelease source = obs_get_source_by_uuid(uuid.c_str());
	if (source) {
		obs_frontend_open_source_properties(source);
	}
}

void ChannelManager::openSourceFiltersByUuid(const std::string &uuid)
{
	OBSSourceAutoRelease source = obs_get_source_by_uuid(uuid.c_str());
	if (source) {
		obs_frontend_open_source_filters(source);
	}
}

std::vector<int> ChannelManager::channelsWithSource(const std::string &uuid) const
{
	return pm::channelsWithSource(state_, uuid);
}

// --- Master ------------------------------------------------------------------

std::vector<MasterFilter> ChannelManager::masterFilters() const
{
	std::vector<MasterFilter> result;
	OBSSourceAutoRelease mix = mixSource();
	if (!mix) {
		return result;
	}
	obs_source_enum_filters(
		mix,
		[](obs_source_t *, obs_source_t *f, void *param) {
			const char *name = obs_source_get_name(f);
			if (strcmp(name, kMasterFilter) == 0) {
				return;
			}
			MasterFilter m;
			m.name = name;
			m.enabled = obs_source_enabled(f);
			OBSDataAutoRelease settings = obs_source_get_settings(f);
			const char *id = obs_source_get_unversioned_id(f);
			auto use = [&](const char *key, double lo, double hi, bool integer) {
				m.key = key;
				m.minimum = lo;
				m.maximum = hi;
				m.integer = integer;
				m.value = integer ? (double)obs_data_get_int(settings, key)
						  : obs_data_get_double(settings, key);
			};
			// The one parameter worth a knob, by filter type.
			if (strcmp(id, "scroll_filter") == 0) {
				const bool vertical = strstr(name, "Vert") || strstr(name, "vert");
				use(vertical ? "speed_y" : "speed_x", -500, 500, false);
			} else if (strcmp(id, "shader_filter") == 0) {
				if (obs_data_has_user_value(settings, "threshold")) {
					use("threshold", 0, 100, false);
				} else if (obs_data_has_user_value(settings, "gridWidth")) {
					use("gridWidth", 1, 32, true);
				}
			} else if (strcmp(id, "color_filter") == 0) {
				use("hue_shift", -180, 180, false);
			} else if (strcmp(id, "sharpness_filter") == 0) {
				use("sharpness", 0, 1, false);
			}
			static_cast<std::vector<MasterFilter> *>(param)->push_back(m);
		},
		&result);
	return result;
}

void ChannelManager::setMasterFilterEnabled(const std::string &name, bool enabled)
{
	OBSSourceAutoRelease mix = mixSource();
	OBSSourceAutoRelease f = mix ? obs_source_get_filter_by_name(mix, name.c_str()) : nullptr;
	if (f) {
		obs_source_set_enabled(f, enabled);
	}
}

void ChannelManager::setMasterFilterValue(const std::string &name, double value)
{
	OBSSourceAutoRelease mix = mixSource();
	OBSSourceAutoRelease f = mix ? obs_source_get_filter_by_name(mix, name.c_str()) : nullptr;
	if (!f) {
		return;
	}
	for (const MasterFilter &m : masterFilters()) {
		if (m.name == name && !m.key.empty()) {
			updateFilter(f, m.key.c_str(), std::clamp(value, m.minimum, m.maximum), m.integer);
		}
	}
}

void ChannelManager::setMasterLevel(double level)
{
	state_.masterLevel = std::clamp(level, 0.0, 1.0);
	// Moving the master fader takes over from a blackout.
	blackout_ = false;
	masterTimer_->stop();
	OBSSourceAutoRelease mix = mixSource();
	OBSSourceAutoRelease master = mix ? obs_source_get_filter_by_name(mix, kMasterFilter) : nullptr;
	updateFilter(master, "opacity", state_.masterLevel);
	edited();
	emit masterChanged();
}

void ChannelManager::toggleBlackout()
{
	if (!state_.configured) {
		return;
	}
	blackout_ = !blackout_;
	animateMaster(blackout_ ? 0.0 : state_.masterLevel, state_.settings.blackoutMs);
	emit masterChanged();
}

void ChannelManager::animateMaster(double target, int ms)
{
	OBSSourceAutoRelease mix = mixSource();
	OBSSourceAutoRelease master = mix ? obs_source_get_filter_by_name(mix, kMasterFilter) : nullptr;
	masterFrom_ = settingDouble(master, "opacity", state_.masterLevel);
	masterTo_ = target;
	masterStartMs_ = QDateTime::currentMSecsSinceEpoch();
	masterDurationMs_ = ms;
	if (ms <= 0) {
		masterTimer_->stop();
		updateFilter(master, "opacity", target);
	} else {
		masterTimer_->start();
	}
}

// --- Snapshots ---------------------------------------------------------------

namespace {

std::string filterJson(obs_source_t *f, bool withEnabled)
{
	if (!f) {
		return {};
	}
	OBSDataAutoRelease settings = obs_source_get_settings(f);
	if (!withEnabled) {
		return obs_data_get_json(settings);
	}
	OBSDataAutoRelease wrapper = obs_data_create();
	obs_data_set_bool(wrapper, "enabled", obs_source_enabled(f));
	obs_data_set_obj(wrapper, "settings", settings);
	return obs_data_get_json(wrapper);
}

void applyFilterJson(obs_source_t *f, const std::string &json, bool withEnabled)
{
	if (!f || json.empty()) {
		return;
	}
	OBSDataAutoRelease data = obs_data_create_from_json(json.c_str());
	if (!data) {
		return;
	}
	if (!withEnabled) {
		obs_source_reset_settings(f, data);
		return;
	}
	OBSDataAutoRelease settings = obs_data_get_obj(data, "settings");
	if (settings) {
		obs_source_reset_settings(f, settings);
	}
	obs_source_set_enabled(f, obs_data_get_bool(data, "enabled"));
}

} // namespace

ChannelSnapshot ChannelManager::captureChannel(int ch) const
{
	ChannelSnapshot s;
	s.sourceUuid = state_.channels[(size_t)ch - 1].sourceUuid;
	if (obs_sceneitem_t *item = mixItem(ch)) {
		s.blendMode = blendName(obs_sceneitem_get_blending_mode(item));
		s.visible = obs_sceneitem_visible(item);
	}
	OBSSourceAutoRelease color = filter(ch, kColorFilter);
	OBSSourceAutoRelease grid = filter(ch, kGridFilter);
	OBSSourceAutoRelease distort = filter(ch, kDistortFilter);
	OBSSourceAutoRelease key = keyFilter(ch);
	OBSSourceAutoRelease opacity = filter(ch, kOpacityFilter);
	s.colorJson = filterJson(color, false);
	s.gridJson = filterJson(grid, true);
	s.distortJson = filterJson(distort, true);
	s.keyJson = filterJson(key, true);
	s.opacity = settingDouble(opacity, "opacity", 1.0);
	return s;
}

Snapshot ChannelManager::captureAll(const std::string &name) const
{
	Snapshot snapshot;
	snapshot.name = name;
	for (int ch = 1; ch <= shownCount(); ++ch) {
		snapshot.channels.push_back(captureChannel(ch));
	}
	return snapshot;
}

void ChannelManager::saveSnapshot(const std::string &name)
{
	if (!state_.configured) {
		return;
	}
	Snapshot snapshot = captureAll(name);
	for (ChannelSnapshot &c : snapshot.channels) {
		c.hasLevels = state_.settings.snapshotsIncludeLevels;
	}
	pm::saveSnapshot(state_, std::move(snapshot));
	edited();
	emit snapshotsChanged();
}

void ChannelManager::overwriteSnapshot(int index)
{
	if (index >= 0 && index < (int)state_.snapshots.size()) {
		saveSnapshot(state_.snapshots[(size_t)index].name);
	}
}

void ChannelManager::applyFx(int ch, const ChannelSnapshot &target)
{
	OBSSourceAutoRelease color = filter(ch, kColorFilter);
	OBSSourceAutoRelease grid = filter(ch, kGridFilter);
	OBSSourceAutoRelease distort = filter(ch, kDistortFilter);
	OBSSourceAutoRelease key = keyFilter(ch);
	applyFilterJson(key, target.keyJson, true);
	applyFilterJson(color, target.colorJson, false);
	applyFilterJson(grid, target.gridJson, true);
	applyFilterJson(distort, target.distortJson, true);
}

void ChannelManager::stepSnapshot(int direction)
{
	const int count = (int)state_.snapshots.size();
	if (count == 0) {
		return;
	}
	const int from = lastSnapshot_ < 0 ? (direction > 0 ? -1 : 0) : lastSnapshot_;
	recallSnapshot(((from + direction) % count + count) % count);
}

void ChannelManager::recallSnapshot(int index)
{
	if (!state_.configured || index < 0 || index >= (int)state_.snapshots.size()) {
		return;
	}
	lastSnapshot_ = index;
	const Snapshot target = state_.snapshots[(size_t)index];
	const auto plan = snapshotRecallPlan(captureAll("live"), target, [](const std::string &uuid) {
		OBSSourceAutoRelease source = obs_get_source_by_uuid(uuid.c_str());
		return source != nullptr;
	});
	for (const ChannelRecall &r : plan) {
		if (r.changeSource) {
			assign(r.channel, r.target.sourceUuid); // crossfades where set
		}
		if (r.changeFx) {
			applyFx(r.channel, r.target);
		}
		if (r.changeBlend) {
			setBlend(r.channel, r.target.blendMode);
		}
		if (r.changeLevels) {
			setOpacity(r.channel, r.target.opacity);
			setVisible(r.channel, r.target.visible);
		}
	}
	blog(LOG_INFO, "[vj-mixer] recalled snapshot \"%s\" (%zu channel(s) changed)", target.name.c_str(),
	     plan.size());
	emit controlsChanged();
}

void ChannelManager::renameSnapshot(int index, const std::string &name)
{
	if (index >= 0 && index < (int)state_.snapshots.size() && !name.empty()) {
		state_.snapshots[(size_t)index].name = name;
		edited();
		emit snapshotsChanged();
	}
}

void ChannelManager::deleteSnapshot(int index)
{
	if (index >= 0 && index < (int)state_.snapshots.size()) {
		state_.snapshots.erase(state_.snapshots.begin() + index);
		edited();
		emit snapshotsChanged();
	}
}

} // namespace pm
