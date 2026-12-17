#include "plugin/visualizer/audio-bus.hpp"

#include <obs-module.h>
#include <util/platform.h>

#include <algorithm>
#include <map>

namespace pm::viz {

namespace {

constexpr uint64_t kSecondNs = 1'000'000'000ull;
constexpr const char *kSourcePrefix = "source:";
constexpr const char *kMixPrefix = "mix:";

std::mutex busMutex;
std::map<std::string, std::weak_ptr<AudioTap>> taps;

bool startsWith(const std::string &text, const char *prefix)
{
	return text.rfind(prefix, 0) == 0;
}

} // namespace

// --- AudioBus ------------------------------------------------------------------

std::string AudioBus::sourceKey(const char *uuid)
{
	return uuid && *uuid ? std::string(kSourcePrefix) + uuid : std::string();
}

std::string AudioBus::mixKey(int track)
{
	return std::string(kMixPrefix) + std::to_string(std::clamp(track, 1, MAX_AUDIO_MIXES));
}

std::shared_ptr<AudioTap> AudioBus::acquire(const std::string &key)
{
	if (key.empty()) {
		return nullptr;
	}
	std::shared_ptr<AudioTap> tap;
	{
		std::lock_guard lock(busMutex);
		auto it = taps.find(key);
		if (it != taps.end()) {
			tap = it->second.lock();
		}
		if (!tap) {
			if (startsWith(key, kSourcePrefix)) {
				tap.reset(new AudioTap(key));
				tap->uuid_ = key.substr(std::char_traits<char>::length(kSourcePrefix));
			} else if (startsWith(key, kMixPrefix)) {
				const int track = std::atoi(key.c_str() + std::char_traits<char>::length(kMixPrefix));
				if (track < 1 || track > MAX_AUDIO_MIXES) {
					return nullptr;
				}
				tap.reset(new AudioTap(key));
				tap->mixIndex_ = track - 1;
			} else {
				return nullptr;
			}
			taps[key] = tap;
			// Forget taps nobody holds any more.
			for (auto i = taps.begin(); i != taps.end();) {
				i = i->second.expired() ? taps.erase(i) : std::next(i);
			}
		}
	}
	tap->ensureAttached();
	return tap;
}

// --- AudioTap ------------------------------------------------------------------

// A second of audio at 48 kHz, plus room for a slow reader.
AudioTap::AudioTap(std::string key) : key_(std::move(key)), ring_(96000) {}

AudioTap::~AudioTap()
{
	detach();
}

bool AudioTap::live() const
{
	const uint64_t last = lastAudioNs_.load();
	return last && os_gettime_ns() - last < kSecondNs;
}

std::string AudioTap::displayName() const
{
	std::lock_guard lock(mutex_);
	if (mixIndex_ >= 0) {
		return "Output mix (track " + std::to_string(mixIndex_ + 1) + ")";
	}
	std::string name;
	if (obs_source_t *source = weak_ ? obs_weak_source_get_source(weak_) : nullptr) {
		const char *n = obs_source_get_name(source);
		name = n ? n : "";
		obs_source_release(source);
	}
	return name;
}

void AudioTap::ensureAttached()
{
	obs_audio_info info = {};
	if (obs_get_audio_info(&info)) {
		sampleRate_ = info.samples_per_sec;
		channels_ = get_audio_channels(info.speakers);
	}

	std::lock_guard lock(mutex_);
	if (mixIndex_ >= 0) {
		if (!mixAttached_) {
			// No conversion: OBS's output format (float planar).
			obs_add_raw_audio_callback((size_t)mixIndex_, nullptr, onMixAudio, this);
			mixAttached_ = true;
		}
		return;
	}

	if (weak_) {
		obs_source_t *source = obs_weak_source_get_source(weak_);
		const bool alive = source && !obs_source_removed(source);
		if (!alive && source) {
			obs_source_remove_audio_capture_callback(source, onSourceAudio, this);
		}
		obs_source_release(source);
		if (alive) {
			return;
		}
		obs_weak_source_release(weak_);
		weak_ = nullptr;
	}
	obs_source_t *source = obs_get_source_by_uuid(uuid_.c_str());
	if (!source) {
		return;
	}
	if (!obs_source_removed(source) && (obs_source_get_output_flags(source) & OBS_SOURCE_AUDIO)) {
		obs_source_add_audio_capture_callback(source, onSourceAudio, this);
		weak_ = obs_source_get_weak_source(source);
		blog(LOG_INFO, "[projection-mapping] visualizer audio: listening to '%s'", obs_source_get_name(source));
	}
	obs_source_release(source);
}

void AudioTap::detach()
{
	std::lock_guard lock(mutex_);
	if (mixAttached_) {
		obs_remove_raw_audio_callback((size_t)mixIndex_, onMixAudio, this);
		mixAttached_ = false;
	}
	if (weak_) {
		// Once removed, no callback is running or will run.
		if (obs_source_t *source = obs_weak_source_get_source(weak_)) {
			obs_source_remove_audio_capture_callback(source, onSourceAudio, this);
			obs_source_release(source);
		}
		obs_weak_source_release(weak_);
		weak_ = nullptr;
	}
}

void AudioTap::write(const struct audio_data *audio)
{
	if (!audio || audio->frames == 0) {
		return;
	}
	const size_t channels = std::clamp<size_t>(channels_.load(), 1, MAX_AV_PLANES);
	const float *planes[MAX_AV_PLANES] = {};
	for (size_t c = 0; c < channels; ++c) {
		planes[c] = reinterpret_cast<const float *>(audio->data[c]);
	}
	ring_.writePlanar(planes, channels, audio->frames);
	lastAudioNs_ = os_gettime_ns();
}

void AudioTap::onSourceAudio(void *param, obs_source_t *, const struct audio_data *audio, bool muted)
{
	// Muted: silent to visualizers too, as to the audience.
	if (muted) {
		return;
	}
	static_cast<AudioTap *>(param)->write(audio);
}

void AudioTap::onMixAudio(void *param, size_t, struct audio_data *audio)
{
	static_cast<AudioTap *>(param)->write(audio);
}

} // namespace pm::viz
