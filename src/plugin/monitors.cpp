#include "plugin/monitors.hpp"

#include <QGuiApplication>
#include <QScreen>
#include <QtGui/qscreen_platform.h>

#include <windows.h>

#include <map>

namespace pm {

namespace {

struct TargetInfo {
	std::string devicePath;
	QString friendlyName;
};

// Maps GDI device names (\.\DISPLAYn) to connector identity.
std::map<QString, TargetInfo> queryDisplayConfig()
{
	std::map<QString, TargetInfo> result;

	UINT32 pathCount = 0, modeCount = 0;
	if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount) != ERROR_SUCCESS) {
		return result;
	}
	std::vector<DISPLAYCONFIG_PATH_INFO> paths(pathCount);
	std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
	if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(), &modeCount, modes.data(), nullptr) !=
	    ERROR_SUCCESS) {
		return result;
	}
	paths.resize(pathCount);

	for (const DISPLAYCONFIG_PATH_INFO &path : paths) {
		DISPLAYCONFIG_SOURCE_DEVICE_NAME source = {};
		source.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
		source.header.size = sizeof(source);
		source.header.adapterId = path.sourceInfo.adapterId;
		source.header.id = path.sourceInfo.id;
		if (DisplayConfigGetDeviceInfo(&source.header) != ERROR_SUCCESS) {
			continue;
		}

		DISPLAYCONFIG_TARGET_DEVICE_NAME target = {};
		target.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
		target.header.size = sizeof(target);
		target.header.adapterId = path.targetInfo.adapterId;
		target.header.id = path.targetInfo.id;
		if (DisplayConfigGetDeviceInfo(&target.header) != ERROR_SUCCESS) {
			continue;
		}

		TargetInfo info;
		info.devicePath = QString::fromWCharArray(target.monitorDevicePath).toStdString();
		info.friendlyName = QString::fromWCharArray(target.monitorFriendlyDeviceName);
		// With cloned displays several targets share a source; keep the first.
		result.emplace(QString::fromWCharArray(source.viewGdiDeviceName), info);
	}
	return result;
}

QString gdiNameForScreen(QScreen *screen)
{
	auto *native = screen->nativeInterface<QNativeInterface::QWindowsScreen>();
	if (!native) {
		return screen->name();
	}
	MONITORINFOEXW info = {};
	info.cbSize = sizeof(info);
	if (!GetMonitorInfoW(native->handle(), &info)) {
		return screen->name();
	}
	return QString::fromWCharArray(info.szDevice);
}

} // namespace

QString MonitorInfo::label() const
{
	QString name = friendlyName.isEmpty() ? QStringLiteral("Unknown display") : friendlyName;
	QString gdi = gdiName;
	gdi.remove(QStringLiteral(R"(\\.\)"));
	return QStringLiteral("%1 - %2 (%3x%4)").arg(gdi, name).arg(pixelSize.width()).arg(pixelSize.height());
}

MonitorRef MonitorInfo::ref() const
{
	return {devicePath, label().toStdString()};
}

std::vector<MonitorInfo> enumerateMonitors()
{
	const auto targets = queryDisplayConfig();

	std::vector<MonitorInfo> monitors;
	for (QScreen *screen : QGuiApplication::screens()) {
		MonitorInfo m;
		m.screen = screen;
		m.gdiName = gdiNameForScreen(screen);
		m.geometry = screen->geometry();
		m.pixelSize = screen->geometry().size() * screen->devicePixelRatio();

		auto it = targets.find(m.gdiName);
		if (it != targets.end() && !it->second.devicePath.empty()) {
			m.devicePath = it->second.devicePath;
			m.friendlyName = it->second.friendlyName;
		} else {
			// No DisplayConfig data; fall back to the less stable GDI name.
			m.devicePath = "gdi:" + m.gdiName.toStdString();
			m.friendlyName = screen->model();
		}
		monitors.push_back(m);
	}
	return monitors;
}

const MonitorInfo *findMonitor(const std::vector<MonitorInfo> &monitors, const MonitorRef &ref)
{
	if (ref.devicePath.empty()) {
		return nullptr;
	}
	for (const MonitorInfo &m : monitors) {
		if (m.devicePath == ref.devicePath) {
			return &m;
		}
	}
	return nullptr;
}

} // namespace pm
