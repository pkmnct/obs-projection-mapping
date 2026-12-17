#pragma once

// A clip's sidecar: <media file>.vj.json (or <media name without
// extension>.vj.json) next to the media, with the prototype's
// video_mapping.json fields:
//
//   {"bpm": 43.1, "bpm_multiplier": 3.0, "loop_start": 0.0,
//    "loop_end": 19.15, "downbeat_start": 3.997}
//
// The Clip source reads it for its defaults; the clip browser reads it for
// the BPM it shows and writes it after a batch analysis.

#include <util/platform.h>

#include <string>

namespace pm::clip {

constexpr const char *kSidecarSuffix = ".vj.json";

// <media name without extension>.vj.json.
inline std::string stemSidecar(const std::string &path)
{
	const size_t slash = path.find_last_of("/\\");
	const size_t dot = path.find_last_of('.');
	if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) {
		return path + kSidecarSuffix;
	}
	return path.substr(0, dot) + kSidecarSuffix;
}

// The sidecar that exists for `path`, or empty.
inline std::string findSidecar(const std::string &path)
{
	if (path.empty()) {
		return {};
	}
	for (const std::string &candidate : {path + kSidecarSuffix, stemSidecar(path)}) {
		if (os_file_exists(candidate.c_str())) {
			return candidate;
		}
	}
	return {};
}

// Where to write the sidecar for `path`: the existing one, or
// <media file>.vj.json.
inline std::string sidecarForWriting(const std::string &path)
{
	const std::string existing = findSidecar(path);
	return existing.empty() ? path + kSidecarSuffix : existing;
}

} // namespace pm::clip
