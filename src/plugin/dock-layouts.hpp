#pragma once

class QMainWindow;
class QMenu;

namespace pm {

// Named snapshots of the OBS main window's dock arrangement (which docks
// are shown, where, and which are floating), so a VJ layout can be switched
// to and from the everyday one. Presets are global, not per scene
// collection, and live in the plugin's config folder.
//
// Returns the submenu to attach to a Tools menu action; it lists the saved
// layouts and has Save and Delete entries.
QMenu *createDockLayoutsMenu(QMainWindow *mainWindow);

} // namespace pm
