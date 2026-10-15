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
	// Windows DisplayConfig target device path. It identifies the GPU
	// connector, so it stays stable across reboots and is unique even when
	// several monitors share a model name (e.g. a row of identical CRTs).
	std::string devicePath;
	QString friendlyName; // from EDID, may be empty for analog displays
	QString gdiName;      // \.\DISPLAYn, changes with enumeration order
	QScreen *screen = nullptr;
	// Monitor rectangle on the Windows desktop in physical pixels, from
	// GetMonitorInfo. Qt's geometry() mixes physical positions with scaled
	// sizes under mixed DPI, so positions and sizes come from here.
	QRect desktopRect;
	QSize pixelSize; // desktopRect.size()

	QString label() const;
	MonitorRef ref() const;
};

std::vector<MonitorInfo> enumerateMonitors();

const MonitorInfo *findMonitor(const std::vector<MonitorInfo> &monitors, const MonitorRef &ref);

} // namespace pm
