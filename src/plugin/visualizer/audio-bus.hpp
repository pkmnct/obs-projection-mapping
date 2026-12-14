#pragma once

// The audio bus: one tap per audio feed, shared by every visualizer that
// listens to it, so ten MilkDrop sources on the same mixer channel add one
// OBS audio callback, not ten.
//
// A feed is named by a key:
//   "source:<uuid>"  an OBS source's audio (an input, desktop audio, a mic,
//                    a media source), after its filters and volume, before
//                    the mix. Chosen by UUID, so renaming keeps it; a
//                    source that is deleted, or not loaded yet, is picked up
//                    again when it (re)appears.
//   "mix:<track>"    OBS's output mix of audio track 1..6, as streamed or
//                    recorded: everything the audience hears.
//
// Audio arrives on OBS's audio thread and goes into the tap's AudioRing;
// visualizers read it from their own threads at their own frame rate.
// Taps are made on first use and dropped with their last user.
//
// The tempo plugin's audio input (tempo/audio-input.*) does its own capture
// today; it can move onto the bus (it needs mono and timestamps, which a
// tap can add) so a DJ mixer feed is captured once for both.

#include "core/visualizer.hpp"

#include <obs.h>

#include <atomic>
#include <memory>
#include <mutex>
#include <string>

namespace pm::viz {

class AudioTap {
public:
	~AudioTap();

	const std::string &key() const { return key_; }
	const AudioRing &ring() const { return ring_; }
	uint32_t sampleRate() const { return sampleRate_.load(); }
	// Whether audio has arrived in the last second.
	bool live() const;
	// A display name for the feed ("Mic/Aux", "Output mix (track 1)");
	// empty while a source is missing.
	std::string displayName() const;

	// Attaches to the source if it is not attached (it may have been
	// loaded or re-created since). Cheap when attached; callers poll it
	// about once a second. Any thread but the audio thread.
	void ensureAttached();

private:
	friend class AudioBus;
	explicit AudioTap(std::string key);
	void detach();

	static void onSourceAudio(void *param, obs_source_t *source, const struct audio_data *audio, bool muted);
	static void onMixAudio(void *param, size_t mixIdx, struct audio_data *audio);
	void write(const struct audio_data *audio);

	const std::string key_;
	AudioRing ring_;
	std::atomic<uint32_t> sampleRate_{48000};
	std::atomic<size_t> channels_{2};
	std::atomic<uint64_t> lastAudioNs_{0};

	mutable std::mutex mutex_;
	std::string uuid_;     // source feeds
	int mixIndex_ = -1;    // mix feeds: 0..5
	bool mixAttached_ = false;
	obs_weak_source_t *weak_ = nullptr;
};

class AudioBus {
public:
	// The tap for `key`, made if needed; null for an empty or malformed
	// key. Any thread.
	static std::shared_ptr<AudioTap> acquire(const std::string &key);

	static std::string sourceKey(const char *uuid);
	static std::string mixKey(int track); // track 1..6
};

} // namespace pm::viz
