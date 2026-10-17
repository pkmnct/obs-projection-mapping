#pragma once

#include <obs-module.h>

#include <QString>

namespace pm {

// `file` in the plugin's config folder (writable, per user); empty if OBS
// gives no path.
inline QString moduleConfigPath(const char *file)
{
	char *path = obs_module_config_path(file);
	QString result = path ? QString::fromUtf8(path) : QString();
	bfree(path);
	return result;
}

// `file` in the plugin's installed data folder; empty if it is not there.
inline QString moduleDataPath(const char *file)
{
	char *path = obs_module_file(file);
	QString result = path ? QString::fromUtf8(path) : QString();
	bfree(path);
	return result;
}

} // namespace pm
