#include "plugin/tempo/audio-input.hpp"

#include <obs-module.h>
#include <util/platform.h>

#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QSlider>
#include <QTimer>
#include <QWidget>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace pm::tempo {

namespace {

constexpr int kDefaultSensitivity = 50;
constexpr uint64_t kSecondNs = 1'000'000'000ull;
// Audio not analyzed for this long is "no audio".
constexpr uint64_t kSilentNs = 2 * kSecondNs;
// The worker drops a backlog longer than this rather than fall behind.
constexpr uint32_t kMaxBacklogSeconds = 2;

const char *kSourceKey = "source_uuid";
const char *kSensitivityKey = "sensitivity";

} // namespace

AudioInput::AudioInput() = default;

AudioInput::~AudioInput()
{
	stop();
}

// --- Lifecycle -----------------------------------------------------------------

void AudioInput::start(obs_data_t *settings)
{
	obs_data_set_default_int(settings, kSensitivityKey, kDefaultSensitivity);
	sensitivity_ = std::clamp((int)obs_data_get_int(settings, kSensitivityKey), 0, 100);
	std::string uuid = obs_data_get_string(settings, kSourceKey);
	{
		std::lock_guard lock(sourceMutex_);
		uuid_ = uuid;
	}
	if (uuid.empty()) {
		return;
	}

	obs_audio_info info = {};
	if (obs_get_audio_info(&info)) {
		sampleRate_ = info.samples_per_sec;
		channels_ = get_audio_channels(info.speakers);
	}
	{
		std::lock_guard lock(queueMutex_);
		stopping_ = false;
		samples_.clear();
		marks_.clear();
	}
	worker_ = std::thread(&AudioInput::work, this);

	attach();
	// Sources load after the plugin, and can be deleted and re-created
	// (undo, scene collections): look for ours until it's there.
	retry_ = std::make_unique<QTimer>();
	retry_->setInterval(1000);
	QObject::connect(retry_.get(), &QTimer::timeout, [this]() { attach(); });
	retry_->start();
}

void AudioInput::stop()
{
	retry_.reset();
	detach();
	if (worker_.joinable()) {
		{
			std::lock_guard lock(queueMutex_);
			stopping_ = true;
		}
		queueReady_.notify_all();
		worker_.join();
	}
	{
		std::lock_guard lock(queueMutex_);
		stopping_ = false;
		samples_.clear();
		marks_.clear();
	}
	{
		std::lock_guard lock(statusMutex_);
		status_ = {};
	}
	std::lock_guard lock(sourceMutex_);
	uuid_.clear();
}

void AudioInput::update(obs_data_t *settings)
{
	const std::string uuid = obs_data_get_string(settings, kSourceKey);
	bool same;
	{
		std::lock_guard lock(sourceMutex_);
		same = uuid == uuid_;
	}
	if (same) {
		sensitivity_ = std::clamp((int)obs_data_get_int(settings, kSensitivityKey), 0, 100);
		return;
	}
	stop();
	start(settings);
}

// --- The source ----------------------------------------------------------------

void AudioInput::attach()
{
	std::string uuid;
	{
		std::lock_guard lock(sourceMutex_);
		if (weak_) {
			obs_source_t *source = obs_weak_source_get_source(weak_);
			const bool alive = source && !obs_source_removed(source);
			obs_source_release(source);
			if (alive) {
				return;
			}
		}
		uuid = uuid_;
	}
	// Deleted (or never found): let go, and look for it again.
	detach();
	if (uuid.empty()) {
		return;
	}
	obs_source_t *source = obs_get_source_by_uuid(uuid.c_str());
	if (!source) {
		return;
	}
	if (obs_source_removed(source) || !(obs_source_get_output_flags(source) & OBS_SOURCE_AUDIO)) {
		obs_source_release(source);
		return;
	}

	// Capture callbacks get audio in OBS's output format: float planar,
	// at the output rate and channel count.
	obs_audio_info info = {};
	if (obs_get_audio_info(&info)) {
		sampleRate_ = info.samples_per_sec;
		channels_ = get_audio_channels(info.speakers);
	}
	obs_source_add_audio_capture_callback(source, onAudio, this);
	{
		std::lock_guard lock(sourceMutex_);
		weak_ = obs_source_get_weak_source(source);
	}
	blog(LOG_INFO, "[projection-mapping] tempo: listening for beats in '%s'", obs_source_get_name(source));
	obs_source_release(source);
}

void AudioInput::detach()
{
	obs_weak_source_t *weak = nullptr;
	{
		std::lock_guard lock(sourceMutex_);
		std::swap(weak, weak_);
	}
	if (!weak) {
		return;
	}
	// A destroyed source took its callbacks with it. Otherwise, once this
	// returns no callback is running or will run.
	if (obs_source_t *source = obs_weak_source_get_source(weak)) {
		obs_source_remove_audio_capture_callback(source, onAudio, this);
		obs_source_release(source);
	}
	obs_weak_source_release(weak);
}

// --- Audio -------------------------------------------------------------------

// The thread the source outputs audio on: mix to mono and hand over.
void AudioInput::onAudio(void *param, obs_source_t *, const struct audio_data *audio, bool)
{
	auto *self = static_cast<AudioInput *>(param);
	if (!audio || audio->frames == 0) {
		return;
	}
	const uint32_t rate = std::max<uint32_t>(1, self->sampleRate_.load());
	const size_t channels = std::clamp<size_t>(self->channels_.load(), 1, MAX_AV_PLANES);

	// Most captures stamp audio with system time; anything else (media
	// files) is timed by when it arrived.
	const uint64_t now = os_gettime_ns();
	const uint64_t duration = (uint64_t)audio->frames * kSecondNs / rate;
	uint64_t ns = audio->timestamp;
	if (ns + kSecondNs < now || ns > now + kSecondNs) {
		ns = now > duration ? now - duration : 0;
	}

	{
		std::lock_guard lock(self->queueMutex_);
		if (self->samples_.size() > (size_t)rate * kMaxBacklogSeconds) {
			self->samples_.clear();
			self->marks_.clear();
		}
		const size_t offset = self->samples_.size();
		self->samples_.resize(offset + audio->frames);
		float *out = self->samples_.data() + offset;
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
		self->marks_.push_back({offset, ns});
	}
	self->queueReady_.notify_one();
}

double AudioInput::threshold() const
{
	// Sensitivity 0 wants confidence 0.6, 100 takes 0.2. Noise stays under
	// about 0.1; clear beats score near 1.
	return 0.6 - 0.4 * (double)sensitivity_.load() / 100.0;
}

void AudioInput::work()
{
	BeatDetector detector((double)sampleRate_.load());
	std::vector<float> samples;
	std::vector<Mark> marks;
	std::vector<BeatEvent> beats;
	for (;;) {
		{
			std::unique_lock lock(queueMutex_);
			queueReady_.wait(lock, [this]() { return stopping_ || !marks_.empty(); });
			if (stopping_) {
				return;
			}
			samples.swap(samples_);
			marks.swap(marks_);
		}

		const auto rate = (double)sampleRate_.load();
		if (rate != detector.sampleRate()) {
			detector.reset(rate);
		}
		beats.clear();
		for (size_t i = 0; i < marks.size(); ++i) {
			const size_t end = i + 1 < marks.size() ? marks[i + 1].offset : samples.size();
			detector.process(samples.data() + marks[i].offset, end - marks[i].offset, marks[i].ns, beats);
		}
		samples.clear();
		marks.clear();

		// Only beats the detector is sure of drive the clock, so a quiet
		// room or a breakdown doesn't; the clock carries on meanwhile.
		const double minConfidence = threshold();
		Service *service = Service::instance();
		for (const BeatEvent &beat : beats) {
			if (service && beat.confidence >= minConfidence) {
				Observation o;
				o.ns = beat.ns;
				o.bpm = beat.bpm;
				o.beat = true;
				service->observe(Source::Audio, o);
			}
		}

		std::lock_guard lock(statusMutex_);
		status_.bpm = detector.bpm();
		status_.confidence = detector.confidence();
		status_.levels = detector.levels();
		status_.lastAudioNs = Service::now();
	}
}

BandLevels AudioInput::levels() const
{
	std::lock_guard lock(statusMutex_);
	if (!status_.lastAudioNs || Service::now() - status_.lastAudioNs > kSilentNs) {
		return {};
	}
	return status_.levels;
}

// --- UI ------------------------------------------------------------------------

std::string AudioInput::statusText() const
{
	std::string name;
	{
		std::lock_guard lock(sourceMutex_);
		if (uuid_.empty()) {
			return "Off: no audio source chosen";
		}
		if (obs_source_t *source = weak_ ? obs_weak_source_get_source(weak_) : nullptr) {
			const char *n = obs_source_get_name(source);
			name = n ? n : "";
			obs_source_release(source);
		} else {
			return "Waiting for its audio source (not found)";
		}
	}

	Status status;
	{
		std::lock_guard lock(statusMutex_);
		status = status_;
	}
	if (!status.lastAudioNs || Service::now() - status.lastAudioNs > kSilentNs) {
		return name + ": no audio";
	}
	if (status.bpm <= 0.0) {
		return name + ": listening for a beat";
	}
	char text[96];
	const int percent = (int)std::lround(status.confidence * 100.0);
	if (status.confidence >= threshold()) {
		std::snprintf(text, sizeof text, ": %.1f BPM, confidence %d%%", status.bpm, percent);
	} else {
		std::snprintf(text, sizeof text, ": no steady beat (%.1f BPM?, confidence %d%%)", status.bpm, percent);
	}
	return name + text;
}

QWidget *AudioInput::createSettingsWidget(obs_data_t *settings, QWidget *parent)
{
	obs_data_set_default_int(settings, kSensitivityKey, kDefaultSensitivity);

	auto *widget = new QWidget(parent);
	auto *form = new QFormLayout(widget);
	form->setContentsMargins(0, 0, 0, 0);

	// Every source with audio: inputs, desktop and mic/aux audio, media.
	struct Item {
		QString name;
		QString uuid;
	};
	std::vector<Item> items;
	obs_enum_sources(
		[](void *param, obs_source_t *source) {
			if (obs_source_get_output_flags(source) & OBS_SOURCE_AUDIO) {
				static_cast<std::vector<Item> *>(param)->push_back(
					{QString::fromUtf8(obs_source_get_name(source)),
					 QString::fromUtf8(obs_source_get_uuid(source))});
			}
			return true;
		},
		&items);
	std::sort(items.begin(), items.end(),
		  [](const Item &a, const Item &b) { return QString::localeAwareCompare(a.name, b.name) < 0; });

	auto *sourceCombo = new QComboBox;
	sourceCombo->addItem("None (off)", QString());
	for (const Item &item : items) {
		sourceCombo->addItem(item.name, item.uuid);
	}
	const QString current = QString::fromUtf8(obs_data_get_string(settings, kSourceKey));
	int index = sourceCombo->findData(current);
	if (index < 0 && !current.isEmpty()) {
		// Kept until another is chosen: it may come back (another scene
		// collection, undo).
		sourceCombo->addItem("(missing source)", current);
		index = sourceCombo->count() - 1;
	}
	sourceCombo->setCurrentIndex(std::max(index, 0));
	QObject::connect(sourceCombo, &QComboBox::activated, widget, [sourceCombo, settings](int i) {
		obs_data_set_string(settings, kSourceKey, sourceCombo->itemData(i).toString().toUtf8().constData());
		if (Service *service = Service::instance()) {
			service->applyInputSettings(Source::Audio);
		}
	});
	form->addRow("Audio source", sourceCombo);

	auto *slider = new QSlider(Qt::Horizontal);
	slider->setRange(0, 100);
	slider->setTracking(false); // applies (and saves) on release
	slider->setValue((int)obs_data_get_int(settings, kSensitivityKey));
	auto *value = new QLabel(QString("%1%").arg(slider->value()));
	value->setMinimumWidth(value->fontMetrics().horizontalAdvance("100%"));
	QObject::connect(slider, &QSlider::sliderMoved, value,
			 [value](int v) { value->setText(QString("%1%").arg(v)); });
	QObject::connect(slider, &QSlider::valueChanged, widget, [value, settings](int v) {
		value->setText(QString("%1%").arg(v));
		obs_data_set_int(settings, kSensitivityKey, v);
		if (Service *service = Service::instance()) {
			service->applyInputSettings(Source::Audio);
		}
	});
	auto *row = new QHBoxLayout;
	row->addWidget(slider, 1);
	row->addWidget(value);
	form->addRow("Sensitivity", row);

	auto *hint = new QLabel("The beat drives the clock only while the detector is sure of it. Higher "
				"sensitivity follows quieter or busier music, but noise may fool it.");
	hint->setWordWrap(true);
	form->addRow(hint);
	return widget;
}

} // namespace pm::tempo
