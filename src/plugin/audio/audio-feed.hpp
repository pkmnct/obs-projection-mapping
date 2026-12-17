#pragma once

// The shared audio analysis: one Feed per audio source analyzed, however
// many consumers use it.
//
// A feed listens to an OBS source (by UUID, so renaming keeps it) or to the
// master mix (key ""), mixes it to mono in OBS's capture callback, and runs
// core/audio-analysis.hpp's SpectrumAnalyzer on a thread of its own. Its
// frames (a power spectrum every 10 ms) go into a short ring that consumers
// read at their own pace: each keeps a cursor, steps its own envelope or
// onset detector per frame and so picks its own band and crossovers. Beat
// Modulate filters are the consumers today; anything else that wants
// per-band audio (a visualizer, a mixer control) uses the same call.
//
// acquire() returns the feed already running for a key or starts one; it
// stops when the last consumer lets go. A source that is missing (scene
// collections load after the plugin) is picked up when it appears.
//
// MilkDrop and other visualizers need the raw audio rather than analysis;
// they choose their source the same way (UUID, "" for the master mix), so
// a single source picker serves both. See sourceChoices().

#include "core/audio-analysis.hpp"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct obs_source;
typedef struct obs_source obs_source_t;
struct obs_weak_source;
typedef struct obs_weak_source obs_weak_source_t;
struct audio_data;

namespace pm::audio {

class Feed {
public:
	// The feed for `sourceKey` ("" = the master mix, otherwise a source
	// UUID). Any thread.
	static std::shared_ptr<Feed> acquire(const std::string &sourceKey);
	~Feed();
	Feed(const Feed &) = delete;
	Feed &operator=(const Feed &) = delete;

	const std::string &key() const { return key_; }
	double frameSeconds() const { return frameSeconds_.load(); }

	// Calls `fn` for each frame since `cursor`, oldest first, and moves
	// the cursor to the newest. A cursor of 0 (new consumer) starts at the
	// newest frame; one that fell more than the ring behind skips ahead.
	// Returns the frames delivered. `fn` runs under the feed's lock: keep
	// it short.
	size_t read(uint64_t &cursor, const std::function<void(const SpectrumFrame &)> &fn) const;

	// Audio has arrived in the last second.
	bool hasAudio() const;
	// "Master mix: playing", "Waiting for its audio source (not found)".
	std::string statusText() const;

	// Every OBS source with audio, sorted by name: (name, uuid).
	static std::vector<std::pair<std::string, std::string>> sourceChoices();

private:
	explicit Feed(std::string key);
	void work();
	bool attach();
	void detach();
	void push(const float *mono, size_t frames);
	static void onSourceAudio(void *param, obs_source_t *source, const audio_data *audio, bool muted);
	static void onMixAudio(void *param, size_t mixIdx, audio_data *audio);
	void onAudio(const audio_data *audio);

	const std::string key_;
	std::atomic<double> frameSeconds_{0.01};
	std::atomic<uint32_t> sampleRate_{48000};
	std::atomic<size_t> channels_{2};
	std::atomic<uint64_t> lastAudioNs_{0};

	mutable std::mutex sourceMutex_;
	obs_weak_source_t *weak_ = nullptr;
	bool mixAttached_ = false;

	std::mutex queueMutex_;
	std::condition_variable queueReady_;
	std::vector<float> samples_;
	bool stopping_ = false;
	std::thread worker_;

	static constexpr size_t kRing = 64;
	mutable std::mutex ringMutex_;
	std::vector<SpectrumFrame> ring_;
	uint64_t newest_ = 0; // sequence number of the newest frame, 0 = none yet; unlike
			      // the analyzer's index it survives a sample rate change
};

} // namespace pm::audio
