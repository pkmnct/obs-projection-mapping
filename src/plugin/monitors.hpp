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
	QRect geometry;  // desktop coordinates, device-independent pixels
	QSize pixelSize; // physical pixels

	QString label() const;
	MonitorRef ref() const;
};

std::vector<MonitorInfo> enumerateMonitors();

const MonitorInfo *findMonitor(const std::vector<MonitorInfo> &monitors, const MonitorRef &ref);

} // namespace pm
