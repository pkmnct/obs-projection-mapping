#pragma once

// projectM on a thread of its own, with its own OpenGL context: renders
// presets into a framebuffer at the source's size and frame rate, fed from
// an audio tap, and hands finished frames to OBS's graphics thread as
// pixels (read back through pixel buffer objects, without stalling).
//
// Rendering off OBS's graphics thread keeps a slow preset (or a slow
// shader compile) from dropping OBS frames, and works whatever OBS renders
// with. Readback costs a copy through system memory per frame; sharing the
// texture with OBS directly (WGL_NV_DX_interop on Windows, IOSurface on
// macOS) is the next step, see docs/milkdrop-exploration.md.
//
// Bad presets: a preset projectM rejects is reported (presetFailed). On
// Windows a crash inside projectM (an access violation, say) is caught on
// this thread: the instance is abandoned, a new one is made, and the
// preset is reported (presetCrashed) so it is never loaded again. A preset
// that hangs stops the heartbeat; the owner can abandon() the renderer and
// start a new one, leaving the stuck thread behind.

#include "plugin/visualizer/audio-bus.hpp"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace pm::viz {

struct RendererConfig {
	uint32_t width = 1280;
	uint32_t height = 720;
	double fps = 60.0;
	uint32_t meshWidth = 48;
	uint32_t meshHeight = 32;
	double softCutSeconds = 3.0;
	float beatSensitivity = 1.0f;
	std::vector<std::string> texturePaths;
};

struct RendererFrame {
	std::vector<uint8_t> pixels; // RGBA8, rows bottom first
	uint32_t width = 0;
	uint32_t height = 0;
	uint64_t serial = 0;
};

class ProjectMRenderer {
public:
	// Called on the render thread, also after abandon(): they must not
	// refer to the owner.
	struct Events {
		// `path` is the preset file.
		std::function<void(const std::string &path, const std::string &message)> presetFailed;
		std::function<void(const std::string &path, const std::string &what)> presetCrashed;
		// The preset rendered cleanly for a while after loading, or was
		// left (another preset, a clean stop) without trouble.
		std::function<void(const std::string &path)> presetSettled;
	};

	ProjectMRenderer(RendererConfig config, Events events);
	// Stops and joins the thread (see abandon for a stuck one).
	~ProjectMRenderer();

	void setAudio(std::shared_ptr<AudioTap> tap);
	// Loads a preset (soft cut when `smooth`). Last request wins.
	void loadPreset(const std::string &path, bool smooth);
	// Renders only while active, one frame per request (OBS's video_tick):
	// requests that pile up while a frame renders make one frame.
	void setActive(bool active);
	void requestFrame();

	// Swaps in the newest frame if it is newer than `frame`. Any thread.
	bool takeFrame(RendererFrame &frame);

	// When the render thread last finished a frame (os_gettime_ns), or 0
	// before the first; and the preset it is on.
	uint64_t heartbeatNs() const;
	std::string currentPreset() const;
	// Set if the renderer could not start (no OpenGL 3.3, ...).
	std::string error() const;

	// Lets go of a stuck render thread without waiting for it: its state
	// lives on with the thread. The object can then be destroyed.
	void abandon();

private:
	struct Shared;
	static void run(std::shared_ptr<Shared> shared);

	std::shared_ptr<Shared> shared_;
	std::thread thread_;
};

// Renders preset thumbnails and animated previews in the OpenDrop VJ cache
// format (core/visualizer.hpp) on a background thread with its own
// context, one preset at a time, guarded like the live renderer. Results go
// to `outputDir`; presets that fail or crash are reported.
class PreviewRenderer {
public:
	struct Job {
		std::string presetPath; // the .milk file
		std::string thumbPath;  // where to write the .rgba, or empty
		std::string stripPath;  // where to write the .strip, or empty
	};
	struct Events {
		// Before a preset is loaded and after it is done (ok = written).
		std::function<void(const Job &job)> started;
		std::function<void(const Job &job, bool ok, const std::string &why)> finished;
		std::function<void()> idle;
	};

	PreviewRenderer(std::vector<std::string> texturePaths, Events events);
	~PreviewRenderer();

	void enqueue(std::vector<Job> jobs);
	void cancel();
	size_t pending() const;

private:
	struct Shared;
	static void run(std::shared_ptr<Shared> shared);

	std::shared_ptr<Shared> shared_;
	std::thread thread_;
};

} // namespace pm::viz
