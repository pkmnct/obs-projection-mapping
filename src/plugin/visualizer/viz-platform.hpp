#pragma once

// What the projectM engine needs from libobs: logging, a clock and thread
// names. In the plugin these are libobs's own. The MilkDrop helper process
// (PM_VIZ_HELPER) has no libobs: it defines the same functions itself and
// sends its log lines to the plugin, which writes them to OBS's log.

#ifdef PM_VIZ_HELPER

#include <cstdint>

enum {
	LOG_ERROR = 100,
	LOG_WARNING = 200,
	LOG_INFO = 300,
	LOG_DEBUG = 400,
};

void blog(int level, const char *format, ...);
uint64_t os_gettime_ns();
void os_set_thread_name(const char *name);

#else

#include <obs-module.h>
#include <util/platform.h>
#include <util/threading.h>

#endif
