#include "plugin/monitors.hpp"

namespace pm {

QString MonitorInfo::label() const
{
	QString name = friendlyName.isEmpty() ? QStringLiteral("Unknown display") : friendlyName;
	QString system = systemName;
#ifdef _WIN32
	system.remove(QStringLiteral(R"(\\.\)"));
#endif
	return QStringLiteral("%1 - %2 (%3x%4)").arg(system, name).arg(pixelSize.width()).arg(pixelSize.height());
}

MonitorRef MonitorInfo::ref() const
{
	return {devicePath, label().toStdString()};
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
