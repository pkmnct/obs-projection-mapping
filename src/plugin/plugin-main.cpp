#include "plugin/layout-store.hpp"
#include "plugin/mapping-controller.hpp"
#include "plugin/control-dock.hpp"
#include "plugin/renderer.hpp"

#include <obs-frontend-api.h>
#include <obs-module.h>

#include <QAction>
#include <QMainWindow>
#include <QMetaObject>
#include <QPointer>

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

void onSave(obs_data_t *saveData, bool saving, void *)
{
	if (!controller) {
		return;
	}
	if (saving) {
		obs_data_t *data = pm::layoutToData(controller->layout());
		obs_data_set_bool(data, "live", controller->live());
		obs_data_set_bool(data, "test_pattern", controller->testPattern());
		obs_data_set_obj(saveData, kSaveKey, data);
		obs_data_release(data);
		return;
	}

	obs_data_t *data = obs_data_get_obj(saveData, kSaveKey);
	pm::Layout layout = pm::layoutFromData(data);
	bool live = data && obs_data_get_bool(data, "live");
	bool testPattern = data && obs_data_get_bool(data, "test_pattern");
	obs_data_release(data);

	// Scene collection loading can happen before the main window is shown;
	// open output windows once the event loop is running.
	QMetaObject::invokeMethod(
		controller.data(),
		[layout = std::move(layout), live, testPattern]() mutable {
			controller->setLayout(std::move(layout));
			controller->setTestPattern(testPattern);
			controller->setLive(live);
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
		controller->setLive(false);
		controller->setLayout({});
		break;
	case OBS_FRONTEND_EVENT_EXIT:
		// Displays and textures must be released while graphics is alive.
		// The frontend drops save callbacks after this, so unhook here.
		controller->shutdown();
		obs_frontend_remove_save_callback(onSave, nullptr);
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

	obs_frontend_add_save_callback(onSave, nullptr);
	obs_frontend_add_event_callback(onFrontendEvent, nullptr);

	blog(LOG_INFO, "[projection-mapping] loaded");
	return true;
}

void obs_module_unload(void)
{
	if (controller) {
		controller->closeAll();
	}
	pm::render::shutdown();
}
