#pragma once

#include "core/layout.hpp"

#include <QRect>
#include <QSize>
#include <QString>

#include <string>
#include <vector>

class QScreen;

namespace pm {

struct MonitorInfo {
	// Persistent display identity: the DisplayConfig target device path on
	// Windows (the GPU connector) or the CoreGraphics display UUID on
	// macOS. Stable across reboots and unique even when several monitors
	// share a model name (e.g. a row of identical CRTs).
	std::string devicePath;
	QString friendlyName; // from EDID, may be empty for analog displays
	QString systemName;   // OS display name (\\.\DISPLAYn on Windows), changes with enumeration order
	QScreen *screen = nullptr;
	// Monitor rectangle on the desktop in physical pixels. On Windows it
	// comes from GetMonitorInfo, because Qt's geometry() mixes physical
	// positions with scaled sizes under mixed DPI.
	QRect desktopRect;
	QSize pixelSize; // desktopRect.size()

	QString label() const;
	MonitorRef ref() const;
};

std::vector<MonitorInfo> enumerateMonitors();

const MonitorInfo *findMonitor(const std::vector<MonitorInfo> &monitors, const MonitorRef &ref);

} // namespace pm
