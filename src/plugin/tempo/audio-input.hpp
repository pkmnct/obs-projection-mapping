#pragma once

// Audio tempo input: finds the beat in an OBS audio source (a DJ mixer's
// line in, a microphone, desktop audio) with core/beat-detect.hpp and
// drives the clock with it while it is sure of the beat.
//
// The source is chosen by UUID, so renaming it keeps it; one that is
// deleted, or not there yet (scene collections load after the plugin), is
// picked up again when a source with that UUID appears. Audio is mixed to
// mono in OBS's capture callback and analyzed on a thread of our own.
//
// Settings (tempo.json, inputs.audio):
//   source_uuid  the source to listen to; empty = off (the default)
//   sensitivity  0..100: higher follows quieter or busier beats, and is
//                more easily fooled by noise

#include "core/beat-detect.hpp"
#include "plugin/tempo/tempo-service.hpp"

#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

class QTimer;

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

	void attach();
	void detach();
	void work();
	double threshold() const;

	static void onAudio(void *param, obs_source_t *source, const struct audio_data *audio, bool muted);

	std::string uuid_;
	std::atomic<int> sensitivity_{50};
	std::unique_ptr<QTimer> retry_;

	// The source listened to; guarded by sourceMutex_ (statusText reads
	// it from any thread).
	mutable std::mutex sourceMutex_;
	obs_weak_source_t *weak_ = nullptr;

	// Audio thread -> worker: mono samples, and where each block starts.
	struct Mark {
		size_t offset;
		uint64_t ns;
	};
	std::mutex queueMutex_;
	std::condition_variable queueReady_;
	std::vector<float> samples_;
	std::vector<Mark> marks_;
	std::atomic<uint32_t> sampleRate_{48000};
	std::atomic<size_t> channels_{2};
	bool stopping_ = false;
	std::thread worker_;

	mutable std::mutex statusMutex_;
	Status status_;
};

} // namespace pm::tempo
