#pragma once

// Clip analysis on a file: decodes it with FFmpeg, scaled down to a few
// dozen pixels across, and runs the core analysis (core/clip-analysis.hpp)
// on the frames. Blocking; the Clip source runs it on a thread of its own.

#include "core/clip-analysis.hpp"

#include <atomic>
#include <string>

namespace pm::clip {

struct FileAnalysis {
	Analysis result;
	double duration = 0.0;   // the media's length
	double sampleRate = 0.0; // frames analysed per second
	size_t frames = 0;       // frames analysed
};

// Analyses at most the first kAnalysisSeconds. Returns false with `error`
// set if the file cannot be decoded; checks `cancel` between frames.
constexpr double kAnalysisSeconds = 120.0;
bool analyzeFile(const std::string &path, const std::atomic<bool> &cancel, FileAnalysis &out, std::string &error);

} // namespace pm::clip
