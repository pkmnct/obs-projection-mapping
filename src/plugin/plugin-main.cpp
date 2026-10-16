#include "plugin/control-dock.hpp"
#include "plugin/layout-store.hpp"
#include "plugin/mapping-controller.hpp"
#include "plugin/renderer.hpp"

#include <obs-frontend-api.h>
#include <obs-hotkey.h>
#include <obs-module.h>

#include <QAction>
#include <QCoreApplication>
#include <QMainWindow>
#include <QMetaObject>
#include <QPointer>

#include <functional>

OBS_DECLARE_MODULE()

MODULE_EXPORT const char *obs_module_name(void)
{
	return "Projection Mapping";
}

MODULE_EXPORT const char *obs_module_description(void)
{
	return "Maps regions of the OBS canvas onto displays and projectors";
}

namespace {

constexpr const char *kSaveKey = "projection-mapping";

// Owned by the OBS main window, which Qt destroys before OBS unloads
// modules; QPointer turns that into a null check instead of a dangling
// pointer.
QPointer<pm::MappingController> controller;

// Global hotkeys. Output windows are frameless, topmost and hide the
// cursor, so there must always be a way to turn them off from the keyboard.
struct Hotkey {
	const char *name;
	const char *description;
	const char *saveKey;
	const char *defaultKey; // OBS key name, or nullptr for unbound
	std::function<void(pm::MappingController *)> action;
	obs_hotkey_id id = OBS_INVALID_HOTKEY_ID;
};

Hotkey hotkeys[] = {
	{"projection_mapping.outputs_off", "Projection Mapping: Turn outputs off", "hotkey_outputs_off", "OBS_KEY_F12",
	 [](pm::MappingController *c) { c->setLive(false); }},
	{"projection_mapping.toggle_live", "Projection Mapping: Toggle outputs live", "hotkey_toggle_live", nullptr,
	 [](pm::MappingController *c) { c->setLive(!c->live()); }},
	{"projection_mapping.toggle_test_pattern", "Projection Mapping: Toggle test pattern",
	 "hotkey_toggle_test_pattern", nullptr, [](pm::MappingController *c) { c->setTestPattern(!c->testPattern()); }},
};

void onHotkey(void *data, obs_hotkey_id, obs_hotkey_t *, bool pressed)
{
	if (!pressed) {
		return;
	}
	auto *hotkey = static_cast<Hotkey *>(data);
	// Hotkeys fire on the OBS hotkey thread; the controller is UI-thread only.
	QMetaObject::invokeMethod(
		qApp,
		[hotkey] {
			if (controller) {
				hotkey->action(controller);
			}
		},
		Qt::QueuedConnection);
}

void loadHotkey(Hotkey &hotkey, obs_data_t *data)
{
	obs_data_array_t *bindings = data ? obs_data_get_array(data, hotkey.saveKey) : nullptr;
	if (!bindings && hotkey.defaultKey) {
		// Default: Ctrl+Shift+<key>.
		bindings = obs_data_array_create();
		obs_data_t *binding = obs_data_create();
		obs_data_set_string(binding, "key", hotkey.defaultKey);
		obs_data_set_bool(binding, "control", true);
		obs_data_set_bool(binding, "shift", true);
		obs_data_array_push_back(bindings, binding);
		obs_data_release(binding);
	}
	if (bindings) {
		obs_hotkey_load(hotkey.id, bindings);
		obs_data_array_release(bindings);
	}
}

void onSave(obs_data_t *saveData, bool saving, void *)
{
	if (!controller) {
		return;
	}

	if (saving) {
		obs_data_t *data = pm::layoutToData(controller->layout());
		obs_data_set_bool(data, "live", controller->live());
		obs_data_set_bool(data, "test_pattern", controller->testPattern());
		for (Hotkey &hotkey : hotkeys) {
			obs_data_array_t *bindings = obs_hotkey_save(hotkey.id);
			obs_data_set_array(data, hotkey.saveKey, bindings);
			obs_data_array_release(bindings);
		}
		obs_data_set_obj(saveData, kSaveKey, data);
		obs_data_release(data);
		return;
	}

	// Apply the layout synchronously so any save that happens before the
	// event loop runs again sees this collection's layout, not an empty one.
	obs_data_t *data = obs_data_get_obj(saveData, kSaveKey);
	controller->setLayout(pm::layoutFromData(data));
	controller->setTestPattern(data && obs_data_get_bool(data, "test_pattern"));
	for (Hotkey &hotkey : hotkeys) {
		loadHotkey(hotkey, data);
	}
	const bool live = data && obs_data_get_bool(data, "live");
	obs_data_release(data);

	// Only opening windows is deferred: collection loading can happen
	// before the main window is shown.
	QMetaObject::invokeMethod(
		controller.data(),
		[live] {
			if (controller) {
				controller->restoreLive(live);
			}
		},
		Qt::QueuedConnection);
}

void onFrontendEvent(enum obs_frontend_event event, void *)
{
	if (!controller) {
		return;
	}
	switch (event) {
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CLEANUP:
		controller->resetForCollectionChange();
		break;
	case OBS_FRONTEND_EVENT_EXIT:
		// Displays, textures and the effect must be released while
		// graphics is alive. The frontend drops save callbacks after
		// this, so unhook here.
		controller->shutdown();
		pm::render::shutdown();
		obs_frontend_remove_save_callback(onSave, nullptr);
		for (Hotkey &hotkey : hotkeys) {
			obs_hotkey_unregister(hotkey.id);
			hotkey.id = OBS_INVALID_HOTKEY_ID;
		}
		break;
	default:
		break;
	}
}

} // namespace

bool obs_module_load(void)
{
	if (!pm::render::init()) {
		return false;
	}

	auto *mainWindow = static_cast<QMainWindow *>(obs_frontend_get_main_window());
	controller = new pm::MappingController(mainWindow);

	auto *dock = new pm::ControlDock(controller, mainWindow, mainWindow);
	obs_frontend_add_dock_by_id("projection-mapping", "Projection Mapping", dock);

	auto *action = static_cast<QAction *>(obs_frontend_add_tools_menu_qaction("Projection Mapping Editor"));
	QObject::connect(action, &QAction::triggered, [mainWindow] {
		if (controller) {
			pm::showEditorWindow(controller, mainWindow);
		}
	});

	for (Hotkey &hotkey : hotkeys) {
		hotkey.id = obs_hotkey_register_frontend(hotkey.name, hotkey.description, onHotkey, &hotkey);
	}

	obs_frontend_add_save_callback(onSave, nullptr);
	obs_frontend_add_event_callback(onFrontendEvent, nullptr);

	blog(LOG_INFO, "[projection-mapping] loaded (version %s)", PM_VERSION);
	return true;
}

void obs_module_unload(void)
{
	// Normally already done on OBS_FRONTEND_EVENT_EXIT; harmless if not
	// (render::shutdown is idempotent and a no-op without graphics).
	pm::render::shutdown();
}
