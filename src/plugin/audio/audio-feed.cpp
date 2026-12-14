#include "plugin/audio/audio-feed.hpp"

#include <obs-module.h>
#include <util/platform.h>

#include <algorithm>
#include <chrono>
#include <map>

namespace pm::audio {

namespace {

constexpr uint64_t kSecondNs = 1'000'000'000ull;
constexpr uint32_t kMaxBacklogSeconds = 2;

std::mutex &registryMutex()
{
	static std::mutex m;
	return m;
}

std::map<std::string, std::weak_ptr<Feed>> &registry()
{
	static std::map<std::string, std::weak_ptr<Feed>> r;
	return r;
}

} // namespace

std::shared_ptr<Feed> Feed::acquire(const std::string &sourceKey)
{
	std::lock_guard lock(registryMutex());
	auto &slot = registry()[sourceKey];
	if (auto feed = slot.lock()) {
		return feed;
	}
	// make_shared can't reach the private constructor.
	std::shared_ptr<Feed> feed(new Feed(sourceKey));
	slot = feed;
	return feed;
}

Feed::Feed(std::string key) : key_(std::move(key))
{
	ring_.resize(kRing);
	obs_audio_info info = {};
	if (obs_get_audio_info(&info)) {
		sampleRate_ = info.samples_per_sec;
		channels_ = get_audio_channels(info.speakers);
	}
	worker_ = std::thread(&Feed::work, this);
}

Feed::~Feed()
{
	{
		std::lock_guard lock(registryMutex());
		auto it = registry().find(key_);
		// A new feed for the key may already have replaced this one.
		if (it != registry().end() && it->second.expired()) {
			registry().erase(it);
		}
	}
	{
		std::lock_guard lock(queueMutex_);
		stopping_ = true;
	}
	queueReady_.notify_all();
	detach();
	if (worker_.joinable()) {
		worker_.join();
	}
	// The worker may have attached again while we were stopping it.
	detach();
}

// --- The source ----------------------------------------------------------------

bool Feed::attach()
{
	// OBS's audio format can change (settings, profile): follow it.
	obs_audio_info info = {};
	if (obs_get_audio_info(&info)) {
		sampleRate_ = info.samples_per_sec;
		channels_ = get_audio_channels(info.speakers);
	}
	if (key_.empty()) {
		std::lock_guard lock(sourceMutex_);
		if (!mixAttached_) {
			obs_add_raw_audio_callback(0, nullptr, onMixAudio, this);
			mixAttached_ = true;
		}
		return true;
	}
	{
		std::lock_guard lock(sourceMutex_);
		if (weak_) {
			obs_source_t *source = obs_weak_source_get_source(weak_);
			const bool alive = source && !obs_source_removed(source);
			obs_source_release(source);
			if (alive) {
				return true;
			}
		}
	}
	// Deleted (or never found): let go and look again.
	detach();
	obs_source_t *source = obs_get_source_by_uuid(key_.c_str());
	if (!source) {
		return false;
	}
	if (obs_source_removed(source) || !(obs_source_get_output_flags(source) & OBS_SOURCE_AUDIO)) {
		obs_source_release(source);
		return false;
	}
	obs_source_add_audio_capture_callback(source, onSourceAudio, this);
	{
		std::lock_guard lock(sourceMutex_);
		weak_ = obs_source_get_weak_source(source);
	}
	blog(LOG_INFO, "[projection-mapping] audio analysis: listening to '%s'", obs_source_get_name(source));
	obs_source_release(source);
	return true;
}

void Feed::detach()
{
	obs_weak_source_t *weak = nullptr;
	bool mix = false;
	{
		std::lock_guard lock(sourceMutex_);
		std::swap(weak, weak_);
		std::swap(mix, mixAttached_);
	}
	if (mix) {
		obs_remove_raw_audio_callback(0, onMixAudio, this);
	}
	if (weak) {
		// A destroyed source took its callbacks with it.
		if (obs_source_t *source = obs_weak_source_get_source(weak)) {
			obs_source_remove_audio_capture_callback(source, onSourceAudio, this);
			obs_source_release(source);
		}
		obs_weak_source_release(weak);
	}
}

// --- Audio ---------------------------------------------------------------------

void Feed::onSourceAudio(void *param, obs_source_t *, const audio_data *audio, bool)
{
	static_cast<Feed *>(param)->onAudio(audio);
}

void Feed::onMixAudio(void *param, size_t, audio_data *audio)
{
	static_cast<Feed *>(param)->onAudio(audio);
}

// OBS's audio thread: mix to mono and hand over.
void Feed::onAudio(const audio_data *audio)
{
	if (!audio || audio->frames == 0) {
		return;
	}
	const uint32_t rate = std::max<uint32_t>(1, sampleRate_.load());
	const size_t channels = std::clamp<size_t>(channels_.load(), 1, MAX_AV_PLANES);
	lastAudioNs_ = os_gettime_ns();
	{
		std::lock_guard lock(queueMutex_);
		if (samples_.size() > (size_t)rate * kMaxBacklogSeconds) {
			samples_.clear();
		}
		const size_t offset = samples_.size();
		samples_.resize(offset + audio->frames);
		float *out = samples_.data() + offset;
		size_t used = 0;
		for (size_t c = 0; c < channels && audio->data[c]; ++c, ++used) {
			const auto *in = reinterpret_cast<const float *>(audio->data[c]);
			for (uint32_t i = 0; i < audio->frames; ++i) {
				out[i] = (c == 0 ? 0.0f : out[i]) + in[i];
			}
		}
		if (used == 0) {
			std::fill(out, out + audio->frames, 0.0f);
		} else if (used > 1) {
			const float scale = 1.0f / (float)used;
			for (uint32_t i = 0; i < audio->frames; ++i) {
				out[i] *= scale;
			}
		}
	}
	queueReady_.notify_one();
}

void Feed::work()
{
	SpectrumAnalyzer analyzer((double)sampleRate_.load());
	frameSeconds_ = analyzer.frameSeconds();
	std::vector<float> samples;
	auto sink = [this](const SpectrumFrame &frame) {
		std::lock_guard lock(ringMutex_);
		const uint64_t seq = newest_ + 1;
		SpectrumFrame &slot = ring_[seq % kRing];
		slot = frame;
		slot.index = seq;
		newest_ = seq;
	};
	for (;;) {
		attach();
		{
			std::unique_lock lock(queueMutex_);
			queueReady_.wait_for(lock, std::chrono::milliseconds(500),
					     [this]() { return stopping_ || !samples_.empty(); });
			if (stopping_) {
				return;
			}
			samples.swap(samples_);
		}
		if (samples.empty()) {
			continue;
		}
		const auto rate = (double)sampleRate_.load();
		if (rate != analyzer.sampleRate()) {
			analyzer.reset(rate);
			frameSeconds_ = analyzer.frameSeconds();
		}
		analyzer.process(samples.data(), samples.size(), sink);
		samples.clear();
	}
}

// --- Consumers -------------------------------------------------------------------

size_t Feed::read(uint64_t &cursor, const std::function<void(const SpectrumFrame &)> &fn) const
{
	std::lock_guard lock(ringMutex_);
	if (newest_ == 0 || cursor >= newest_) {
		return 0;
	}
	uint64_t first = cursor + 1;
	if (cursor == 0) {
		first = newest_;
	} else if (newest_ - cursor >= kRing) {
		first = newest_ - kRing + 1;
	}
	size_t delivered = 0;
	for (uint64_t i = first; i <= newest_; ++i, ++delivered) {
		fn(ring_[i % kRing]);
	}
	cursor = newest_;
	return delivered;
}

bool Feed::hasAudio() const
{
	const uint64_t last = lastAudioNs_.load();
	return last && os_gettime_ns() - last < kSecondNs;
}

std::string Feed::statusText() const
{
	std::string name = "Master mix";
	if (!key_.empty()) {
		obs_source_t *source = obs_get_source_by_uuid(key_.c_str());
		if (!source) {
			return "Waiting for its audio source (not found)";
		}
		const char *n = obs_source_get_name(source);
		name = n ? n : "";
		obs_source_release(source);
	}
	return name + (hasAudio() ? ": listening" : ": no audio");
}

std::vector<std::pair<std::string, std::string>> Feed::sourceChoices()
{
	std::vector<std::pair<std::string, std::string>> items;
	obs_enum_sources(
		[](void *param, obs_source_t *source) {
			if (obs_source_get_output_flags(source) & OBS_SOURCE_AUDIO) {
				static_cast<std::vector<std::pair<std::string, std::string>> *>(param)->emplace_back(
					obs_source_get_name(source), obs_source_get_uuid(source));
			}
			return true;
		},
		&items);
	std::sort(items.begin(), items.end());
	return items;
}

} // namespace pm::audio
