#pragma once

// Audio tempo input: finds the beat in an audio input (a DJ mixer's line
// in, a microphone, desktop audio, the master mix) with
// core/beat-detect.hpp and drives the clock with it while it is sure of
// the beat.
//
// It listens through the shared audio feed (plugin/audio/audio-feed.hpp):
// the input is captured once for beat detection, band modulation and
// visualizers alike, and the feed's gain, channels and visual offset apply
// here too. Blocks arrive on the feed's worker thread with their time.
//
// Settings (tempo.json, inputs.audio):
//   source_uuid  the feed key: a source UUID, "line:<device id>" or
//                "mix:1" (the master mix); empty = off (the default).
//                The name predates line-in and is kept for old settings.
//   sensitivity  0..100: higher follows quieter or busier beats, and is
//                more easily fooled by noise

#include "core/beat-detect.hpp"
#include "plugin/tempo/tempo-service.hpp"

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace pm::audio {
class Feed;
}

namespace pm::tempo {

class AudioInput : public TempoInput {
public:
	AudioInput();
	~AudioInput() override;

	Source source() const override { return Source::Audio; }
	void start(obs_data_t *settings) override;
	void stop() override;
	// A new sensitivity applies at once; a new source restarts.
	void update(obs_data_t *settings) override;
	std::string statusText() const override;
	QWidget *createSettingsWidget(obs_data_t *settings, QWidget *parent) override;

	// The source's band levels, 0..1, for modulators. Any thread.
	BandLevels levels() const;

private:
	struct Status {
		double bpm = 0.0;
		double confidence = 0.0;
		BandLevels levels;
		uint64_t lastAudioNs = 0;
	};

	// The feed's worker thread.
	void onBlock(const float *mono, size_t count, uint32_t rate, uint64_t ns);
	double threshold() const;

	std::atomic<int> sensitivity_{50};

	// UI thread.
	std::string key_;
	std::shared_ptr<pm::audio::Feed> feed_;
	uint64_t listener_ = 0;

	// The feed's worker thread only (start/stop add and remove the
	// listener around it).
	BeatDetector detector_;
	std::vector<BeatEvent> beats_;

	mutable std::mutex statusMutex_;
	Status status_;
	std::shared_ptr<pm::audio::Feed> statusFeed_; // for statusText, any thread
};

} // namespace pm::tempo
