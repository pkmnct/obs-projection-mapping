#include "plugin/clip/clip-source.hpp"

#include "core/clip.hpp"
#include "plugin/clip/clip-analyzer.hpp"
#include "plugin/clip/clip-cache.hpp"
#include "plugin/clip/clip-sidecar.hpp"
#include "plugin/tempo/tempo-service.hpp"

#include <obs-module.h>
#include <util/platform.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>

namespace pm::clip {

namespace {

constexpr const char *kId = "pm_clip_source";

// Settings keys. The tempo and loop ones match the sidecar (and the
// prototype's video_mapping.json).
constexpr const char *kFile = "file";
constexpr const char *kMode = "mode";
constexpr const char *kBpm = "bpm";
constexpr const char *kMultiplier = "bpm_multiplier";
constexpr const char *kLoopStart = "loop_start";
constexpr const char *kLoopEnd = "loop_end";
constexpr const char *kDownbeat = "downbeat_start";
constexpr const char *kLoopBeats = "loop_beats";
constexpr const char *kQuantize = "quantize";
constexpr const char *kQuantizeBeats = "quantize_beats";
constexpr const char *kLoop = "loop";
constexpr const char *kCacheMb = "cache_mb";
constexpr const char *kStatus = "clip_status";
constexpr const char *kAnalyze = "analyze";
constexpr const char *kAnalysisStatus = "analysis_status";
constexpr const char *kSaveSidecar = "save_sidecar";

constexpr int kDefaultCacheMb = 1024;
constexpr int kDefaultQuantizeBeats = 8;

constexpr const char *kFileFilter = "Video files (*.mov *.mp4 *.m4v *.mkv *.webm *.avi *.mxf *.mpg *.ts);;"
				    "All files (*.*)";

struct Clip {
	obs_source_t *source = nullptr;
	obs_weak_source_t *weak = nullptr;
	FrameCache cache;

	// Written by update (UI thread), applied by the next tick.
	std::mutex mutex;
	Settings settings;
	Quantize quantize = Quantize::Bar;
	int quantizeBeats = kDefaultQuantizeBeats;
	FrameCache::Config cacheConfig;
	bool changed = true;

	// Graphics thread only: tick, activate and the media actions run
	// there.
	Playhead playhead;
	double duration = 0.0;
	// Atomic: show/hide run on whichever thread changes the showing count
	// (the UI thread for previews and pre-roll), and the media actions on
	// theirs.
	std::atomic<bool> launchPending{true};
	std::atomic<bool> showing{false};
	FramePtr shown;
	double lastBeat = 0.0;

	// Read by the media control getters from any thread.
	std::atomic<int64_t> timeMs{0};
	std::atomic<int64_t> durationMs{0};
	std::atomic<int> mediaState{OBS_MEDIA_STATE_NONE};

	// An explicit launch (the clip browser's "launch_at" proc): the beat
	// the downbeat lands on, applied once frames are coming. Going on air
	// before `explicitUntil` does not relaunch.
	std::atomic<bool> launchRequested{false};
	std::atomic<double> launchAt{0.0};
	std::atomic<uint64_t> explicitUntil{0};
	// A frame of the current file has been output since it was opened.
	std::atomic<bool> hasFrame{false};

	std::thread analysis;
	std::atomic<bool> analyzing{false};
	std::atomic<bool> cancelAnalysis{false};
};

std::string name(const Clip *clip)
{
	const char *n = obs_source_get_name(clip->source);
	return n ? n : "";
}

// --- Sidecar -------------------------------------------------------------------

// The sidecar's values become this source's defaults, so a value set in
// the properties still wins, and clearing it falls back to the sidecar.
void applySidecarDefaults(obs_data_t *settings, const std::string &path)
{
	const std::string sidecar = findSidecar(path);
	obs_data_t *data = sidecar.empty() ? nullptr : obs_data_create_from_json_file(sidecar.c_str());
	if (!sidecar.empty() && !data) {
		blog(LOG_WARNING, "[projection-mapping] clip: could not read %s", sidecar.c_str());
	}
	auto value = [data](const char *key, double fallback) {
		if (!data) {
			return fallback;
		}
		obs_data_item_t *item = obs_data_item_byname(data, key);
		if (!item) {
			return fallback;
		}
		const double v = obs_data_item_get_double(item);
		obs_data_item_release(&item);
		return std::isfinite(v) ? v : fallback;
	};
	obs_data_set_default_double(settings, kBpm, value(kBpm, 0.0));
	obs_data_set_default_double(settings, kMultiplier, value(kMultiplier, 1.0));
	obs_data_set_default_double(settings, kLoopStart, value(kLoopStart, 0.0));
	obs_data_set_default_double(settings, kLoopEnd, value(kLoopEnd, 0.0));
	obs_data_set_default_double(settings, kDownbeat, value(kDownbeat, 0.0));
	obs_data_set_default_int(settings, kLoopBeats, (long long)std::lround(value(kLoopBeats, 0.0)));
	obs_data_release(data);
}

bool saveSidecar(obs_data_t *settings, std::string &written)
{
	const std::string path = obs_data_get_string(settings, kFile);
	if (path.empty()) {
		return false;
	}
	written = sidecarForWriting(path);
	obs_data_t *data = obs_data_create();
	for (const char *key : {kBpm, kMultiplier, kLoopStart, kLoopEnd, kDownbeat}) {
		obs_data_set_double(data, key, obs_data_get_double(settings, key));
	}
	if (obs_data_get_int(settings, kLoopBeats) > 0) {
		obs_data_set_int(data, kLoopBeats, obs_data_get_int(settings, kLoopBeats));
	}
	// An explicit save replaces the whole file: keep the old one as .bak.
	const bool ok = obs_data_save_json_pretty_safe(data, written.c_str(), "tmp", "bak");
	obs_data_release(data);
	return ok;
}

// --- Status ------------------------------------------------------------------

std::string megabytes(size_t bytes)
{
	char text[32];
	std::snprintf(text, sizeof(text), "%.0f MB", (double)bytes / (1024.0 * 1024.0));
	return text;
}

std::string statusText(const FrameCache &cache, const Settings &settings)
{
	const FrameCache::Status s = cache.status();
	switch (s.phase) {
	case FrameCache::Phase::Closed:
		return cache.isOpen() ? "Opening..." : "No file (or not showing)";
	case FrameCache::Phase::Opening:
		return "Opening...";
	case FrameCache::Phase::Failed:
		return "Error: " + s.error;
	case FrameCache::Phase::Ready:
		break;
	}
	char text[512];
	std::snprintf(text, sizeof(text), "%s %dx%d, %.2f fps, %.2f s%s. ", s.info.codec.c_str(), s.info.width,
		      s.info.height, s.info.frameRate, s.info.duration, s.info.intraOnly ? " (intra-only)" : "");
	std::string out = text;
	if (s.whole) {
		std::snprintf(text, sizeof(text), "Whole loop cached: %zu of %zu frames, %s.", s.frames, s.loopFrames,
			      megabytes(s.bytes).c_str());
	} else {
		std::snprintf(text, sizeof(text), "Streaming: the loop needs %s, over the limit or the %s shared by all clips.",
			      megabytes(s.neededBytes).c_str(), megabytes(FrameCache::kGlobalBudget).c_str());
	}
	out += text;
	Playhead playhead;
	playhead.configure(settings, s.info.duration);
	if (settings.mode != Mode::Free && playhead.mode() == Mode::Free) {
		out += " No clip BPM: playing free.";
	}
	return out;
}

obs_media_state mediaState(const Clip *clip, bool hasFile, FrameCache::Phase phase)
{
	if (!hasFile) {
		return OBS_MEDIA_STATE_NONE;
	}
	if (phase == FrameCache::Phase::Failed) {
		return OBS_MEDIA_STATE_ERROR;
	}
	switch (clip->playhead.state()) {
	case State::Stopped:
		return OBS_MEDIA_STATE_STOPPED;
	case State::Waiting:
	case State::Playing:
		return OBS_MEDIA_STATE_PLAYING;
	case State::Paused:
		return OBS_MEDIA_STATE_PAUSED;
	case State::Ended:
		return OBS_MEDIA_STATE_ENDED;
	}
	return OBS_MEDIA_STATE_NONE;
}

// --- Tempo ---------------------------------------------------------------------

// The clock at `ns`; a fixed 120 BPM if the tempo service is gone.
tempo::Snapshot clockAt(uint64_t ns)
{
	if (tempo::Service *service = tempo::Service::instance()) {
		return service->snapshot(ns);
	}
	tempo::Snapshot s;
	s.beat = (double)ns * 1e-9 * s.bpm / 60.0;
	return s;
}

uint64_t frameIntervalNs()
{
	obs_video_info ovi = {};
	if (!obs_get_video_info(&ovi) || ovi.fps_num == 0) {
		return 16'666'667;
	}
	return (uint64_t)ovi.fps_den * 1'000'000'000ull / ovi.fps_num;
}

// --- Callbacks -----------------------------------------------------------------

const char *getName(void *)
{
	return "Clip";
}

void getDefaults(obs_data_t *settings)
{
	obs_data_set_default_string(settings, kMode, modeKey(Mode::BeatLock));
	obs_data_set_default_double(settings, kBpm, 0.0);
	obs_data_set_default_double(settings, kMultiplier, 1.0);
	obs_data_set_default_double(settings, kLoopStart, 0.0);
	obs_data_set_default_double(settings, kLoopEnd, 0.0);
	obs_data_set_default_double(settings, kDownbeat, 0.0);
	obs_data_set_default_int(settings, kLoopBeats, 0);
	obs_data_set_default_string(settings, kQuantize, quantizeKey(Quantize::Bar));
	obs_data_set_default_int(settings, kQuantizeBeats, kDefaultQuantizeBeats);
	obs_data_set_default_bool(settings, kLoop, true);
	obs_data_set_default_int(settings, kCacheMb, kDefaultCacheMb);
}

void update(void *data, obs_data_t *settings)
{
	auto *clip = static_cast<Clip *>(data);
	const std::string path = obs_data_get_string(settings, kFile);
	applySidecarDefaults(settings, path);

	Settings s;
	s.mode = modeFromKey(obs_data_get_string(settings, kMode)).value_or(Mode::BeatLock);
	s.bpm = std::max(0.0, obs_data_get_double(settings, kBpm));
	s.multiplier = obs_data_get_double(settings, kMultiplier);
	s.loopStart = std::max(0.0, obs_data_get_double(settings, kLoopStart));
	s.loopEnd = std::max(0.0, obs_data_get_double(settings, kLoopEnd));
	s.downbeat = std::max(0.0, obs_data_get_double(settings, kDownbeat));
	s.loopBeats = (double)std::max(0LL, obs_data_get_int(settings, kLoopBeats));
	s.loop = obs_data_get_bool(settings, kLoop);

	FrameCache::Config config;
	config.path = path;
	config.loopStart = s.loopStart;
	config.loopEnd = s.loopEnd;
	config.downbeat = s.downbeat;
	config.limitBytes = (size_t)std::max(0LL, obs_data_get_int(settings, kCacheMb)) << 20;

	std::lock_guard lock(clip->mutex);
	clip->settings = s;
	clip->quantize = quantizeFromKey(obs_data_get_string(settings, kQuantize)).value_or(Quantize::Bar);
	clip->quantizeBeats = (int)obs_data_get_int(settings, kQuantizeBeats);
	clip->cacheConfig = config;
	clip->changed = true;
}

// proc void launch_at(in float beat): starts the clip with its downbeat on
// `beat` of the tempo clock (now or later), as soon as its frames are
// ready. Going on air within a few seconds of that beat does not relaunch.
void procLaunchAt(void *data, calldata_t *params)
{
	auto *clip = static_cast<Clip *>(data);
	const double beat = calldata_float(params, "beat");
	const uint64_t now = os_gettime_ns();
	const tempo::Snapshot snap = clockAt(now);
	const double wait = snap.bpm > 0.0 ? std::max(0.0, beat - snap.beat) * 60.0 / snap.bpm : 0.0;
	clip->launchAt = beat;
	clip->explicitUntil = now + (uint64_t)((wait + 5.0) * 1e9);
	clip->launchRequested = true;
}

// proc void is_ready(out bool ready): the requested launch is applied and
// a frame is showing, or the file failed to open (nothing to wait for).
void procIsReady(void *data, calldata_t *params)
{
	auto *clip = static_cast<Clip *>(data);
	const bool failed = clip->cache.status().phase == FrameCache::Phase::Failed;
	calldata_set_bool(params, "ready", failed || (!clip->launchRequested && clip->hasFrame));
}

void *create(obs_data_t *settings, obs_source_t *source)
{
	auto *clip = new Clip();
	clip->source = source;
	clip->weak = obs_source_get_weak_source(source);
	proc_handler_t *procs = obs_source_get_proc_handler(source);
	proc_handler_add(procs, "void launch_at(in float beat)", procLaunchAt, clip);
	proc_handler_add(procs, "void is_ready(out bool ready)", procIsReady, clip);
	// Frames are made for the moment they show: no buffering.
	obs_source_set_async_unbuffered(source, true);
	update(clip, settings);
	return clip;
}

void destroy(void *data)
{
	auto *clip = static_cast<Clip *>(data);
	clip->cancelAnalysis = true;
	if (clip->analysis.joinable()) {
		clip->analysis.join();
	}
	clip->cache.close();
	obs_weak_source_release(clip->weak);
	delete clip;
}

void show(void *data)
{
	static_cast<Clip *>(data)->showing = true;
}

void hide(void *data)
{
	// Frees the decoded frames; showing again decodes them again.
	auto *clip = static_cast<Clip *>(data);
	clip->showing = false;
	// Shown again, it is ready only once the reopened cache has a frame out.
	clip->hasFrame = false;
	clip->cache.close();
}

void activate(void *data)
{
	// Going on air (re)launches on the next quantize boundary, unless it
	// was just launched for this.
	auto *clip = static_cast<Clip *>(data);
	if (os_gettime_ns() > clip->explicitUntil) {
		clip->launchPending = true;
	}
}

void launch(Clip *clip, const tempo::Snapshot &now, Quantize quantize, int beats)
{
	const double interval = quantizeBeats(quantize, beats, now.quantum);
	const double at = interval > 0.0 ? tempo::nextBoundary(now.beat, interval) : now.beat;
	clip->playhead.launch(now.beat, at);
	blog(LOG_DEBUG, "[projection-mapping] clip '%s': launch at beat %.3f (now %.3f, %s)", name(clip).c_str(), at,
	     now.beat, quantizeLabel(quantize));
	obs_source_media_started(clip->source);
}

void videoTick(void *data, float seconds)
{
	auto *clip = static_cast<Clip *>(data);
	// The frame chosen now shows on the next render: aim for then.
	const uint64_t now = os_gettime_ns();
	const tempo::Snapshot snap = clockAt(now + frameIntervalNs());

	Quantize quantize;
	int quantizeBeats;
	bool hasFile;
	{
		std::lock_guard lock(clip->mutex);
		hasFile = !clip->cacheConfig.path.empty();
		quantize = clip->quantize;
		quantizeBeats = clip->quantizeBeats;
		if (clip->changed) {
			clip->changed = false;
			if (clip->cacheConfig.path != clip->cache.config().path) {
				clip->duration = 0.0;
				clip->launchPending = true;
				clip->shown = nullptr;
				clip->hasFrame = false;
				obs_source_output_video(clip->source, nullptr);
			}
			if (clip->showing && !(clip->cacheConfig == clip->cache.config())) {
				clip->cache.open(clip->cacheConfig);
			}
			clip->playhead.configure(clip->settings, clip->duration);
		}
		if (clip->showing && !clip->cache.isOpen() && hasFile) {
			clip->cache.open(clip->cacheConfig);
		}
	}

	const FrameCache::Status status = clip->cache.status();
	if (status.phase == FrameCache::Phase::Ready && status.info.duration != clip->duration) {
		clip->duration = status.info.duration;
		clip->playhead.configure(clip->playhead.settings(), clip->duration);
		clip->durationMs = (int64_t)std::llround(clip->duration * 1000.0);
	}

	if (clip->launchRequested && status.phase == FrameCache::Phase::Ready) {
		clip->launchRequested = false;
		clip->launchPending = false;
		clip->playhead.launch(snap.beat, clip->launchAt);
		obs_source_media_started(clip->source);
	}
	if (clip->launchPending && status.phase == FrameCache::Phase::Ready) {
		clip->launchPending = false;
		launch(clip, snap, quantize, quantizeBeats);
	}

	const State before = clip->playhead.state();
	const double time = clip->playhead.update(snap, seconds);
	if (before != State::Ended && clip->playhead.state() == State::Ended) {
		obs_source_media_ended(clip->source);
	}
	clip->cache.setPlayhead(time, clip->playhead.speed());

	FramePtr frame = clip->cache.frameAt(time);
	if (frame && frame != clip->shown) {
		obs_source_frame out = frame->toObs();
		out.timestamp = now;
		obs_source_output_video(clip->source, &out);
		clip->shown = frame;
		clip->hasFrame = true;
	}

	if (std::floor(snap.beat) != std::floor(clip->lastBeat)) {
		// With obs64 --verbose: which frame each beat shows.
		const double fps = status.info.frameRate;
		blog(LOG_DEBUG,
		     "[projection-mapping] clip '%s': beat %.3f (%.1f BPM, launch %.3f) -> %s %.4f s, frame %lld; "
		     "showing %.4f s (%ux%u)",
		     name(clip).c_str(), snap.beat, snap.bpm, clip->playhead.launchBeat(),
		     modeKey(clip->playhead.mode()), time, (long long)frameAt(time, fps),
		     clip->shown ? clip->shown->time : -1.0, obs_source_get_width(clip->source),
		     obs_source_get_height(clip->source));
	}
	clip->lastBeat = snap.beat;

	clip->timeMs = (int64_t)std::llround(time * 1000.0);
	clip->mediaState = mediaState(clip, hasFile, status.phase);
}

// --- Media controls --------------------------------------------------------------

void mediaPlayPause(void *data, bool pause)
{
	auto *clip = static_cast<Clip *>(data);
	const State state = clip->playhead.state();
	if (!pause && (state == State::Stopped || state == State::Ended)) {
		clip->launchPending = true;
	} else {
		clip->playhead.setPaused(pause);
	}
}

void mediaRestart(void *data)
{
	static_cast<Clip *>(data)->launchPending = true;
}

void mediaStop(void *data)
{
	auto *clip = static_cast<Clip *>(data);
	clip->launchPending = false;
	clip->playhead.stop();
}

// Next and previous move by a bar.
void mediaJump(Clip *clip, double bars)
{
	const tempo::Snapshot now = clockAt(os_gettime_ns());
	clip->playhead.jump(bars * now.quantum, now.beat);
}

void mediaNext(void *data)
{
	mediaJump(static_cast<Clip *>(data), 1.0);
}

void mediaPrevious(void *data)
{
	mediaJump(static_cast<Clip *>(data), -1.0);
}

int64_t mediaGetDuration(void *data)
{
	return static_cast<Clip *>(data)->durationMs;
}

int64_t mediaGetTime(void *data)
{
	return static_cast<Clip *>(data)->timeMs;
}

void mediaSetTime(void *data, int64_t ms)
{
	auto *clip = static_cast<Clip *>(data);
	clip->launchPending = false;
	clip->playhead.seek((double)ms / 1000.0, clockAt(os_gettime_ns()).beat);
}

obs_media_state mediaGetState(void *data)
{
	return (obs_media_state) static_cast<Clip *>(data)->mediaState.load();
}

// --- Analysis ------------------------------------------------------------------

struct AnalysisDone {
	obs_weak_source_t *weak;
	bool ok;
	FileAnalysis analysis;
	std::string error;
};

std::string analysisText(const FileAnalysis &a)
{
	const Analysis &r = a.result;
	char text[256];
	if (r.bpm <= 0.0) {
		std::snprintf(text, sizeof(text), "No tempo found; loop %.3f-%.3f s.", r.loopStart, r.loopEnd);
	} else {
		std::snprintf(text, sizeof(text),
			      "%.2f BPM x %g (confidence %.0f%%), loop %.3f-%.3f s, downbeat %.3f s.", r.bpm,
			      r.multiplier, r.confidence * 100.0, r.loopStart, r.loopEnd, r.downbeat);
	}
	return text;
}

// UI thread: writes the results into the source's settings.
void applyAnalysis(void *param)
{
	auto *done = static_cast<AnalysisDone *>(param);
	obs_source_t *source = obs_weak_source_get_source(done->weak);
	if (source) {
		obs_data_t *settings = obs_source_get_settings(source);
		if (done->ok) {
			const AnalysisSettings r = analysisSettings(done->analysis);
			obs_data_t *changes = obs_data_create();
			if (r.hasTempo) {
				obs_data_set_double(changes, kBpm, r.bpm);
				obs_data_set_double(changes, kMultiplier, r.multiplier);
				obs_data_set_double(changes, kDownbeat, r.downbeat);
			}
			obs_data_set_double(changes, kLoopStart, r.loopStart);
			obs_data_set_double(changes, kLoopEnd, r.loopEnd);
			obs_data_set_default_string(settings, kAnalysisStatus, analysisText(done->analysis).c_str());
			obs_source_update(source, changes);
			obs_data_release(changes);
			blog(LOG_INFO, "[projection-mapping] clip '%s': analysed %zu frames at %.2f/s: %s",
			     obs_source_get_name(source), done->analysis.frames, done->analysis.sampleRate,
			     analysisText(done->analysis).c_str());
		} else {
			obs_data_set_default_string(settings, kAnalysisStatus, ("Failed: " + done->error).c_str());
		}
		obs_data_release(settings);
		obs_source_update_properties(source);
		obs_source_release(source);
	}
	obs_weak_source_release(done->weak);
	delete done;
}

bool onAnalyze(obs_properties_t *, obs_property_t *, void *data)
{
	auto *clip = static_cast<Clip *>(data);
	if (clip->analyzing) {
		return false;
	}
	obs_data_t *settings = obs_source_get_settings(clip->source);
	const std::string path = obs_data_get_string(settings, kFile);
	obs_data_set_default_string(settings, kAnalysisStatus, path.empty() ? "Choose a file first." : "Analysing...");
	obs_data_release(settings);
	if (path.empty()) {
		return true;
	}
	if (clip->analysis.joinable()) {
		clip->analysis.join(); // finished: `analyzing` is false
	}
	clip->analyzing = true;
	clip->cancelAnalysis = false;
	obs_weak_source_addref(clip->weak);
	clip->analysis = std::thread([clip, path] {
		auto *done = new AnalysisDone{clip->weak, false, {}, {}};
		done->ok = analyzeFile(path, clip->cancelAnalysis, done->analysis, done->error);
		clip->analyzing = false;
		obs_queue_task(OBS_TASK_UI, applyAnalysis, done, false);
	});
	return true;
}

bool onSaveSidecar(obs_properties_t *, obs_property_t *, void *data)
{
	auto *clip = static_cast<Clip *>(data);
	obs_data_t *settings = obs_source_get_settings(clip->source);
	std::string written;
	const bool ok = saveSidecar(settings, written);
	obs_data_set_default_string(settings, kAnalysisStatus,
				    ok ? ("Saved " + written).c_str() : "Could not save the sidecar.");
	obs_data_release(settings);
	return true;
}

bool onQuantizeChanged(obs_properties_t *props, obs_property_t *, obs_data_t *settings)
{
	const bool beats = quantizeFromKey(obs_data_get_string(settings, kQuantize)) == Quantize::Beats;
	obs_property_set_visible(obs_properties_get(props, kQuantizeBeats), beats);
	return true;
}

obs_properties_t *getProperties(void *data)
{
	auto *clip = static_cast<Clip *>(data);
	obs_properties_t *props = obs_properties_create();

	obs_properties_add_path(props, kFile, "File", OBS_PATH_FILE, kFileFilter, nullptr);

	obs_property_t *mode = obs_properties_add_list(props, kMode, "Mode", OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_STRING);
	for (int i = 0; i < kModeCount; ++i) {
		obs_property_list_add_string(mode, modeLabel((Mode)i), modeKey((Mode)i));
	}
	obs_property_set_long_description(mode,
					  "Beat lock: the clip's downbeat lands on the launch beat and every loop after, "
					  "so it never drifts. Speed follow: plays at the tempo's speed. Free: plays at 1x. "
					  "Without a clip BPM it plays free.");

	obs_property_t *p = obs_properties_add_float(props, kBpm, "Clip BPM (0 = unknown)", 0.0, 999.0, 0.01);
	obs_property_float_set_suffix(p, " BPM");
	p = obs_properties_add_float(props, kMultiplier, "BPM multiplier", 0.0625, 16.0, 0.001);
	obs_property_set_long_description(p, "The clip plays as BPM x multiplier, e.g. a clip pulsing at 43 BPM "
					     "with 3 plays as 129 BPM.");
	p = obs_properties_add_float(props, kLoopStart, "Loop start", 0.0, 86400.0, 0.001);
	obs_property_float_set_suffix(p, " s");
	p = obs_properties_add_float(props, kLoopEnd, "Loop end (0 = end of the file)", 0.0, 86400.0, 0.001);
	obs_property_float_set_suffix(p, " s");
	p = obs_properties_add_float(props, kDownbeat, "Downbeat", 0.0, 86400.0, 0.001);
	obs_property_float_set_suffix(p, " s");
	obs_property_set_long_description(p, "Where beat 1 of a bar is in the media. Launches start here.");
	obs_properties_add_int(props, kLoopBeats, "Beats per loop (0 = auto)", 0, 1024, 1);
	obs_properties_add_bool(props, kLoop, "Loop");

	obs_property_t *quantize = obs_properties_add_list(props, kQuantize, "Launch quantize", OBS_COMBO_TYPE_LIST,
							   OBS_COMBO_FORMAT_STRING);
	for (int i = 0; i < kQuantizeCount; ++i) {
		obs_property_list_add_string(quantize, quantizeLabel((Quantize)i), quantizeKey((Quantize)i));
	}
	obs_property_set_long_description(quantize, "Going on air, Restart and Play after Stop start the clip on "
						    "this boundary of the tempo clock.");
	obs_property_set_modified_callback(quantize, onQuantizeChanged);
	obs_properties_add_int(props, kQuantizeBeats, "Quantize beats", 1, 64, 1);

	p = obs_properties_add_int(props, kCacheMb, "Frame cache limit", 64, 16384, 64);
	obs_property_int_set_suffix(p, " MB");
	obs_property_set_long_description(p, "A loop whose decoded frames fit is decoded once and kept, for "
					     "instant beat lock. Bigger ones stream from the file.");

	obs_data_t *settings = obs_source_get_settings(clip->source);
	{
		std::lock_guard lock(clip->mutex);
		obs_data_set_default_string(settings, kStatus, statusText(clip->cache, clip->settings).c_str());
	}
	obs_data_release(settings);
	obs_properties_add_text(props, kStatus, "Status", OBS_TEXT_INFO);

	obs_properties_add_button2(props, kAnalyze, "Analyze (tempo, loop, downbeat)", onAnalyze, clip);
	obs_properties_add_text(props, kAnalysisStatus, "Analysis", OBS_TEXT_INFO);
	obs_properties_add_button2(props, kSaveSidecar, "Save to sidecar (.vj.json)", onSaveSidecar, clip);
	return props;
}

} // namespace

void registerSource()
{
	obs_source_info info = {};
	info.id = kId;
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_ASYNC_VIDEO | OBS_SOURCE_CONTROLLABLE_MEDIA;
	info.icon_type = OBS_ICON_TYPE_MEDIA;
	info.get_name = getName;
	info.create = create;
	info.destroy = destroy;
	info.update = update;
	info.get_defaults = getDefaults;
	info.get_properties = getProperties;
	info.show = show;
	info.hide = hide;
	info.activate = activate;
	info.video_tick = videoTick;
	info.media_play_pause = mediaPlayPause;
	info.media_restart = mediaRestart;
	info.media_stop = mediaStop;
	info.media_next = mediaNext;
	info.media_previous = mediaPrevious;
	info.media_get_duration = mediaGetDuration;
	info.media_get_time = mediaGetTime;
	info.media_set_time = mediaSetTime;
	info.media_get_state = mediaGetState;
	obs_register_source(&info);
}

void shutdownSources()
{
	FrameCache::waitForWorkers(2000);
}

} // namespace pm::clip
