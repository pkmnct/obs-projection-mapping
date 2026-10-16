#pragma once

// The VJ mixer data model. Hardware and the dock bind to stable channels
// (CH 1..CH n); sources are loaded into channels from a library:
//
//   Mix scene (Main Scene)
//    +- CH n:     channel scene, holds only the Opacity filter (the fader)
//        +- CH n FX: holds the loaded source and the channel effects
//                    (key, hue, grid, distort); lane previews render this
//
// Sources are referenced by UUID so renaming them breaks nothing. Item
// placements are stored relative to the canvas so they survive switching
// between profiles with different canvas sizes.

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace pm {

constexpr int kMaxChannels = 32;
constexpr int kHardwareStrips = 6; // MPD24: F1..F6 and K1..K6

// How a source is sized inside its channel.
enum class FitMode {
	Free,    // the transform as placed by hand
	Fit,     // scale to fit inside the canvas (letterbox)
	Fill,    // scale to cover the canvas, cropping the overflow
	Stretch, // stretch to the canvas
};

// Mirrors obs_bounds_type; the plugin static_asserts that they match.
enum class BoundsType {
	None = 0,
	Stretch = 1,
	ScaleInner = 2,
	ScaleOuter = 3,
	ScaleToWidth = 4,
	ScaleToHeight = 5,
	MaxOnly = 6,
};

constexpr uint32_t kAlignTopLeft = 1 | 4; // OBS_ALIGN_LEFT | OBS_ALIGN_TOP

// A scene item transform in pixels, as libobs's obs_transform_info plus
// crop.
struct PixelTransform {
	double posX = 0.0, posY = 0.0;
	double rot = 0.0;
	double scaleX = 1.0, scaleY = 1.0;
	uint32_t alignment = kAlignTopLeft;
	BoundsType boundsType = BoundsType::None;
	uint32_t boundsAlignment = 0;
	double boundsX = 0.0, boundsY = 0.0;
	bool cropToBounds = false;
	int cropLeft = 0, cropTop = 0, cropRight = 0, cropBottom = 0;
};

// A transform in libobs's canvas-relative units: the origin is the canvas
// centre and 1.0 is half the canvas height on both axes. Scale is stored
// with the canvas height it was measured at. OBS keeps its own items this
// way, so a recalled placement moves exactly as a loaded item would when
// the canvas size changes.
struct SourcePlacement {
	FitMode fit = FitMode::Fit;
	double posX = 0.0, posY = 0.0;
	double rot = 0.0;
	double scaleX = 1.0, scaleY = 1.0;
	double scaleRefHeight = 0.0; // canvas height scale was measured at; 0 = unknown
	uint32_t alignment = kAlignTopLeft;
	BoundsType boundsType = BoundsType::None;
	uint32_t boundsAlignment = 0;
	double boundsX = 0.0, boundsY = 0.0;
	bool cropToBounds = false;
	int cropLeft = 0, cropTop = 0, cropRight = 0, cropBottom = 0;
};

struct CanvasSize {
	double width = 0.0;
	double height = 0.0;
};

SourcePlacement placementFromPixels(const PixelTransform &t, CanvasSize canvas, FitMode fit = FitMode::Free);
PixelTransform placementToPixels(const SourcePlacement &p, CanvasSize canvas);

// The transform for a fit mode: bounds covering the whole canvas. Crop is
// kept from `base` (source effects such as a crop travel with the source).
// Free returns `base` unchanged.
PixelTransform fitTransform(FitMode fit, CanvasSize canvas, const PixelTransform &base = {});

struct Channel {
	std::string sourceUuid; // empty when nothing is loaded
	int transitionMs = -1;  // crossfade on swap; -1 = the global default
};

// The channel's FX and mix settings at a moment. FX settings are opaque
// JSON (obs_data) strings; the core compares but never parses them.
struct ChannelSnapshot {
	std::string sourceUuid;
	std::string blendMode = "normal";
	std::string colorJson;   // Color Correction (hue)
	std::string gridJson;    // Grid shader, plus its enabled state
	std::string distortJson; // Distort shader, plus its enabled state
	std::string keyJson;     // Chroma Key, plus its enabled state; empty in older snapshots
	bool hasLevels = false;  // opacity and mute are included
	double opacity = 1.0;
	bool visible = true;

	bool operator==(const ChannelSnapshot &) const = default;
};

struct Snapshot {
	std::string name;
	std::vector<ChannelSnapshot> channels;
};

struct MixerSettings {
	std::string mixScene = "Main Scene";
	std::string gridShader = "D:/OBS Config/Shaders/Repeat Grid.shader";
	std::string distortShader = "D:/OBS Config/Shaders/Custom VHS.shader";
	int channelCount = kHardwareStrips; // channels shown; extra ones are kept
	int transitionMs = 0;               // default crossfade on swap, 0 = cut
	int blackoutMs = 500;
	int previewFps = 30;
	bool livePreviews = true;            // live library tiles
	bool snapshotsIncludeLevels = false; // snapshots store opacity and mute
	// How sources fill the output when they are new to the library, have
	// no saved placement, or are reset. Never Free.
	FitMode defaultFit = FitMode::Stretch;
};

struct MixerState {
	bool configured = false; // channel scenes exist in this collection
	MixerSettings settings;
	// Every channel ever created; only the first settings.channelCount are
	// shown. Lowering the count keeps the rest (and their scenes).
	std::vector<Channel> channels;
	std::map<std::string, SourcePlacement> placements; // by source UUID
	std::vector<std::string> library;                  // source UUIDs
	std::vector<Snapshot> snapshots;
	double masterLevel = 1.0; // master fader position (restored after blackout)
};

// Channel names. Channel numbers are 1-based, as on the hardware.
std::string channelSceneName(int number); // "CH 3"
std::string channelFxSceneName(int number); // "CH 3 FX"
constexpr const char *kLibrarySceneName = "VJ Library";

// Hardware hint shown on a lane, e.g. "F1 / K1", or "mouse only".
std::string hardwareHint(int number);

// --- Operations (all take 1-based channel numbers) ------------------------

// Grows the channel list if needed. Returns the clamped count.
int setChannelCount(MixerState &state, int count);

// Loads a source into a channel; returns the previously loaded UUID.
// Unknown channel numbers are ignored and return an empty string. The
// source is added to the library if it is not there yet.
std::string assign(MixerState &state, int channel, const std::string &sourceUuid);
std::string clear(MixerState &state, int channel);

// Channels (1-based) the source is loaded in, among the shown channels.
std::vector<int> channelsWithSource(const MixerState &state, const std::string &sourceUuid);

void rememberPlacement(MixerState &state, const std::string &sourceUuid, const SourcePlacement &placement);
std::optional<SourcePlacement> recallPlacement(const MixerState &state, const std::string &sourceUuid);

void addToLibrary(MixerState &state, const std::string &sourceUuid);
void removeFromLibrary(MixerState &state, const std::string &sourceUuid);

// Saves (or overwrites, when a snapshot of that name exists) a snapshot.
// Returns its index.
int saveSnapshot(MixerState &state, Snapshot snapshot);

struct ChannelRecall {
	int channel = 0; // 1-based
	bool changeSource = false;
	bool changeFx = false;
	bool changeBlend = false;
	bool changeLevels = false;
	ChannelSnapshot target;
};

// What recalling `target` over the live `current` state changes. Channels
// that already match are skipped. The key is only compared when both have
// one: a snapshot saved before channels had a key leaves it alone, and a
// channel whose key filter is gone does not count as changed forever. A channel whose saved source no longer
// exists is skipped entirely, rather than half applied. Levels are only
// compared when the target has them.
std::vector<ChannelRecall> snapshotRecallPlan(const Snapshot &current, const Snapshot &target,
					      const std::function<bool(const std::string &)> &sourceExists);

// --- First-time setup -------------------------------------------------------

// Channel number from an "N - Name" source name, or 0.
int channelPrefix(const std::string &name);

struct SeedCandidate {
	std::string uuid;
	std::string name;
	bool inMix = false;      // has an item in the mix scene
	bool visibleInMix = false;
	int mixOrder = -1;       // item position in the mix scene, 0 = bottom
};

// Picks a starting source for each channel from "N - " name prefixes. When
// several sources share a prefix, one visible in the mix wins (the topmost
// if several are), then one in the mix, then the first listed. Returns one
// UUID per channel, empty where nothing matched.
std::vector<std::string> seedFromPrefixes(const std::vector<SeedCandidate> &candidates, int channelCount);

} // namespace pm
