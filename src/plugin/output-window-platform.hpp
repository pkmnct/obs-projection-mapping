#pragma once

#include <QtGlobal>
#include <QWindow>

namespace pm::platform {

#ifdef __APPLE__
// Raises a native window above the menu bar and Dock (when topmost), keeps
// it visible when OBS is in the background, and sizes it to its screen.
// Returns false when the native window does not exist yet.
bool pinOutputWindow(WId winId, bool topmost);
#endif

} // namespace pm::platform
