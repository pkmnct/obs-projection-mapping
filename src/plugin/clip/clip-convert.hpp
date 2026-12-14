#pragma once

// "Convert for VJ": transcodes a clip (any codec FFmpeg decodes) to HAP in a
// QuickTime .mov, so it plays from the GPU in the Clip source: a Hap clip is
// DXT1 textures, Hap Alpha DXT5 with alpha, Hap Q scaled YCoCg DXT5 (more
// colour precision).
//
// OBS's FFmpeg has no HAP encoder (it needs libsnappy), so frames are
// decoded with FFmpeg, compressed to DXT here (stb_dxt), Snappy-packed, and
// muxed with FFmpeg's MOV muxer. Audio is not kept. The converted clip's
// time line is the original's, so a `.vj.json` sidecar (BPM, loop, downbeat)
// carries over unchanged and is copied beside it.
//
// The functions block until done: call them from a thread of your own (the
// clip library dock does) and cancel through the progress callback. The
// calling thread drops to background priority, and the work uses half the
// cores, so a conversion does not starve a live OBS.

#include "core/hap.hpp"

#include <functional>
#include <string>
#include <vector>

namespace pm::clip {

enum class HapKind {
	Hap,      // DXT1: RGB, 1/8 the size of RGBA
	HapAlpha, // DXT5: RGBA, 1/4
	HapQ,     // YCoCg DXT5: RGB, best colour, 1/4
};
constexpr int kHapKindCount = 3;

const char *hapKindLabel(HapKind kind);
const char *hapKindKey(HapKind kind);
HapKind hapKindFromKey(const std::string &key, HapKind fallback = HapKind::Hap);
pm::hap::Format hapKindFormat(HapKind kind);

struct ConvertOptions {
	HapKind kind = HapKind::Hap;
	// Where converted clips go; empty = beside the original.
	std::string outputDir;
	// Replace an existing converted clip (otherwise it is left and counts
	// as done).
	bool overwrite = false;
	// Snappy chunks per frame; 1 = one block, N lets a decoder unpack the
	// frame on N threads.
	int chunks = 1;
};

struct ConvertResult {
	std::string input;
	std::string output;
	std::string sidecar; // the sidecar written beside the output, if any
	bool ok = false;
	bool skipped = false; // already HAP, or the output already exists
	bool cancelled = false;
	std::string error;
	size_t frames = 0;
	unsigned long long inputBytes = 0;
	unsigned long long outputBytes = 0;
};

// `fraction` of this file done, 0 to 1. Return false to cancel.
using ProgressFn = std::function<bool(double fraction)>;
// File `index` of `count` (the one at `file`) is `fraction` done.
using FolderProgressFn = std::function<bool(size_t index, size_t count, const std::string &file, double fraction)>;

// Where `input` converts to: "name.hap.mov", "name.hapa.mov", "name.hapq.mov".
std::string convertedPath(const std::string &input, HapKind kind, const std::string &outputDir = {});

ConvertResult convertToHap(const std::string &input, const ConvertOptions &options, const ProgressFn &progress = {});

// The video files in `folder` (and below it if `recursive`), skipping
// converted clips and sidecars.
std::vector<std::string> findClips(const std::string &folder, bool recursive);

std::vector<ConvertResult> convertFolder(const std::string &folder, bool recursive, const ConvertOptions &options,
					 const FolderProgressFn &progress = {});

// The `.vj.json` beside a clip: "clip.mov.vj.json" or "clip.vj.json".
std::string sidecarFor(const std::string &path);      // the one that exists, or empty
std::string sidecarPathFor(const std::string &path);  // where to write one: "clip.vj.json"

} // namespace pm::clip
