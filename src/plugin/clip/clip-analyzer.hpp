#pragma once

// Clip analysis on a file: decodes it with FFmpeg, scaled down to a few
// dozen pixels across, and runs the core analysis (core/clip-analysis.hpp)
// on the frames. Blocking; the Clip source runs it on a thread of its own.

#include "core/clip-analysis.hpp"

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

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

// An analysis as the Clip source's settings (and the sidecar) hold it:
// rounded to milliseconds, and a loop to the end of the media as 0.
struct AnalysisSettings {
	bool hasTempo = false; // bpm, multiplier and downbeat are set
	double bpm = 0.0;
	double multiplier = 1.0;
	double downbeat = 0.0;
	double loopStart = 0.0;
	double loopEnd = 0.0;
};
AnalysisSettings analysisSettings(const FileAnalysis &analysis);

// Writes the analysis into the sidecar of `mediaPath` (clip-sidecar.hpp),
// keeping any other fields it has. `written` is the sidecar's path.
bool writeAnalysisSidecar(const std::string &mediaPath, const FileAnalysis &analysis, std::string &written);

// One frame of the media at about `time`, scaled to fit maxWidth x
// maxHeight, as 8-bit RGBA rows (width * 4 bytes each).
struct Thumbnail {
	int width = 0;
	int height = 0;
	std::vector<uint8_t> rgba;
	double duration = 0.0; // the media's length
};
bool decodeThumbnail(const std::string &path, double time, int maxWidth, int maxHeight, Thumbnail &out,
		     std::string &error);

} // namespace pm::clip
