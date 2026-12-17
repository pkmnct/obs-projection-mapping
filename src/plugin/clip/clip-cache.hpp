#pragma once

// The frames a clip needs, decoded ahead on a thread of its own, so the
// render thread only looks frames up.
//
//   Whole loop  if the loop's decoded frames fit the clip's memory limit
//               (and the budget shared by all clips), every frame of the
//               loop is decoded once, nearest the playhead first, and kept:
//               any time can be shown at once, as beat lock needs
//   Window      otherwise frames from just behind the playhead to half a
//               second ahead (at its speed), wrapping round the loop, plus
//               the first half second of the loop and from the downbeat,
//               so wrapping and relaunching do not wait for a seek.
//               Intra-only codecs (HAP, ProRes, DNxHR, MJPEG) seek to any
//               frame cheaply; long-GOP ones (H.264, HEVC) decode on from
//               the keyframe before it.
//
// Opening and closing never wait for the decoding thread: a closed one
// finishes its current frame and exits on its own.

#include "plugin/clip/clip-decoder.hpp"

#include <cstddef>
#include <memory>
#include <mutex>
#include <string>

namespace pm::clip {

class FrameCache {
public:
	// All clips' whole-loop caches together stay under this.
	static constexpr size_t kGlobalBudget = size_t(4096) << 20;
	// The window around the playhead, in seconds of playback.
	static constexpr double kAheadSeconds = 0.5;
	// Kept decoded from the loop start and the downbeat in window mode.
	static constexpr double kPinnedSeconds = 0.5;

	struct Config {
		std::string path;
		double loopStart = 0.0;
		double loopEnd = 0.0; // 0 = the end of the media
		double downbeat = 0.0;
		size_t limitBytes = size_t(1024) << 20;
		// HAP stays compressed for the GPU (a fraction of the memory);
		// false decodes it to pictures like other codecs.
		bool compressed = true;

		bool operator==(const Config &) const = default;
	};

	enum class Phase {
		Closed,
		Opening,
		Ready,
		Failed,
	};

	struct Status {
		Phase phase = Phase::Closed;
		std::string error;
		MediaInfo info;
		bool whole = false;     // the whole loop is (being) cached
		size_t neededBytes = 0; // the whole loop's estimated size
		size_t bytes = 0;       // held now
		size_t frames = 0;      // held now
		size_t loopFrames = 0;  // frames in the loop
	};

	FrameCache() = default;
	~FrameCache();
	FrameCache(const FrameCache &) = delete;
	FrameCache &operator=(const FrameCache &) = delete;

	// Starts decoding `config`, dropping what was held. Any thread.
	void open(const Config &config);
	void close();
	bool isOpen() const;
	Config config() const;

	// Where the playhead is and how fast it moves, in media seconds per
	// second.
	void setPlayhead(double time, double speed);

	// The frame showing at `time`; failing that, the nearest one just
	// before it (while decoding catches up). Null if there is none close.
	FramePtr frameAt(double time) const;

	Status status() const;

	// Bytes reserved by whole-loop caches across all clips.
	static size_t budgetUsed();
	// obs_module_unload: waits (up to `timeoutMs`) for closed decoding
	// threads to exit, since they run the module's code.
	static void waitForWorkers(int timeoutMs);

	class Worker;

private:
	std::shared_ptr<Worker> current() const;

	mutable std::mutex mutex_;
	std::shared_ptr<Worker> worker_;
	Config config_;
};

} // namespace pm::clip
