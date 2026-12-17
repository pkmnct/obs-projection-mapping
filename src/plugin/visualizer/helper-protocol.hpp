#pragma once

// The MilkDrop helper process (pm-milkdrop-helper.exe) and the plugin talk
// over two named pipes, in messages, and frames come back through shared
// memory. Nothing is inherited: the helper opens the pipes by their names
// (random, made with FILE_FLAG_FIRST_PIPE_INSTANCE; the plugin checks the
// client is its helper), and the plugin duplicates the frame memory's
// handle into it. An inherited handle could also leak into any other
// process OBS starts at that moment, which would keep a dead helper's pipe
// open.
//
// Why a process: projectM runs preset code from files we don't control,
// and the OpenGL driver can wedge a process for good (AMD's, when a Remote
// Desktop session disconnects mid-frame). In a helper, a crash or a wedge
// costs only the helper: the plugin kills it and starts a new one, and OBS
// carries on. See docs/milkdrop-exploration.md.
//
// A message: a Header, then `size` bytes of payload, written with Writer
// and read with Reader (little-endian fields as laid out in memory; both
// ends are the same build).
//
// Frames: a FrameHeader, then three slots of width * height * 4 bytes
// (RGBA8, rows bottom first). The helper writes a free slot, then swaps it
// with `latest`, marked fresh (kFresh); the plugin swaps a fresh `latest`
// with the slot it last read. Each side always owns one slot, so neither
// waits for the other.

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace pm::viz::helper {

constexpr const char *kExeName = "pm-milkdrop-helper.exe";
// The helper's exit code after a crash it caught and reported: the process
// can't be trusted after one, so it exits for a fresh one to take over.
constexpr uint32_t kExitAfterCrash = 3;

enum class Msg : uint32_t {
	// Plugin -> helper.
	Config = 1, // Config::write, first message
	Audio = 2,  // interleaved stereo floats
	Load = 3,   // u8 smooth, string path
	Active = 4, // u8
	Frame = 5,  // render one frame
	Job = 6,    // preview job: string preset, thumb, strip
	Cancel = 7, // drop queued preview jobs
	Quit = 8,

	// Helper -> plugin.
	Log = 101,      // u32 level, string text
	Status = 102,   // Status::write
	Event = 103,    // u8 EventKind, string path, string text
	Started = 104,  // preview: string preset, thumb, strip
	Finished = 105, // preview: string preset, thumb, strip, u8 ok, u8 atFault, string why
	Idle = 106,     // preview: the queue ran empty
};

enum class EventKind : uint8_t { Loading, Failed, Crashed, Refused, Settled };

struct Header {
	uint32_t type;
	uint32_t size;
};
// Larger messages are a broken stream.
constexpr uint32_t kMaxMessage = 64u << 20;

class Writer {
public:
	explicit Writer(Msg type) { bytes_.resize(sizeof(Header)); type_ = type; }
	Writer &u8(uint8_t v) { return raw(&v, 1); }
	Writer &u32(uint32_t v) { return raw(&v, 4); }
	Writer &u64(uint64_t v) { return raw(&v, 8); }
	Writer &f32(float v) { return raw(&v, 4); }
	Writer &f64(double v) { return raw(&v, 8); }
	Writer &str(const std::string &s)
	{
		u32((uint32_t)s.size());
		return raw(s.data(), s.size());
	}
	Writer &raw(const void *data, size_t size)
	{
		const size_t at = bytes_.size();
		bytes_.resize(at + size);
		if (size) {
			std::memcpy(bytes_.data() + at, data, size);
		}
		return *this;
	}
	// The whole message, header included.
	const std::vector<uint8_t> &finish()
	{
		Header h{(uint32_t)type_, (uint32_t)(bytes_.size() - sizeof(Header))};
		std::memcpy(bytes_.data(), &h, sizeof h);
		return bytes_;
	}

private:
	Msg type_;
	std::vector<uint8_t> bytes_;
};

class Reader {
public:
	Reader(const uint8_t *data, size_t size) : p_(data), end_(data + size) {}
	uint8_t u8() { uint8_t v = 0; raw(&v, 1); return v; }
	uint32_t u32() { uint32_t v = 0; raw(&v, 4); return v; }
	uint64_t u64() { uint64_t v = 0; raw(&v, 8); return v; }
	float f32() { float v = 0; raw(&v, 4); return v; }
	double f64() { double v = 0; raw(&v, 8); return v; }
	std::string str()
	{
		const uint32_t n = u32();
		if (!ok_ || (size_t)(end_ - p_) < n) {
			ok_ = false;
			return {};
		}
		std::string s(reinterpret_cast<const char *>(p_), n);
		p_ += n;
		return s;
	}
	void raw(void *out, size_t n)
	{
		if (!ok_ || (size_t)(end_ - p_) < n) {
			ok_ = false;
			return;
		}
		std::memcpy(out, p_, n);
		p_ += n;
	}
	const uint8_t *rest() const { return p_; }
	size_t left() const { return (size_t)(end_ - p_); }
	bool ok() const { return ok_; }

private:
	const uint8_t *p_;
	const uint8_t *end_;
	bool ok_ = true;
};

// Live mode's settings; width 0 means preview mode (texture paths and the
// dump folder only).
struct Config {
	uint32_t width = 0, height = 0, meshWidth = 48, meshHeight = 32;
	double fps = 60.0, softCutSeconds = 3.0;
	float beatSensitivity = 1.0f;
	std::string dumpFolder;
	uint64_t frameMapping = 0; // the frame memory's handle, in the helper
	std::vector<std::string> texturePaths;

	std::vector<uint8_t> write() const
	{
		Writer w(Msg::Config);
		w.u32(width).u32(height).u32(meshWidth).u32(meshHeight).f64(fps).f64(softCutSeconds).f32(beatSensitivity);
		w.str(dumpFolder).u64(frameMapping).u32((uint32_t)texturePaths.size());
		for (const std::string &p : texturePaths) {
			w.str(p);
		}
		return w.finish();
	}
	bool read(Reader &r)
	{
		width = r.u32();
		height = r.u32();
		meshWidth = r.u32();
		meshHeight = r.u32();
		fps = r.f64();
		softCutSeconds = r.f64();
		beatSensitivity = r.f32();
		dumpFolder = r.str();
		frameMapping = r.u64();
		const uint32_t n = r.u32();
		for (uint32_t i = 0; i < n && r.ok(); ++i) {
			texturePaths.push_back(r.str());
		}
		return r.ok();
	}
};

// The live renderer's state, times on os_gettime_ns's clock
// (QueryPerformanceCounter: the same in every process).
struct Status {
	uint64_t startedNs = 0, heartbeatNs = 0, loadingSinceNs = 0;
	std::string current, active, error;

	bool operator==(const Status &) const = default;
	std::vector<uint8_t> write() const
	{
		return Writer(Msg::Status)
			.u64(startedNs)
			.u64(heartbeatNs)
			.u64(loadingSinceNs)
			.str(current)
			.str(active)
			.str(error)
			.finish();
	}
	bool read(Reader &r)
	{
		startedNs = r.u64();
		heartbeatNs = r.u64();
		loadingSinceNs = r.u64();
		current = r.str();
		active = r.str();
		error = r.str();
		return r.ok();
	}
};

struct FrameHeader {
	uint32_t width;
	uint32_t height;
	volatile long latest; // slot index | kFresh (Interlocked*)
	uint32_t pad;
	uint64_t serial[3];
};
constexpr long kFresh = 4;
constexpr size_t kFrameHeaderSize = 64;
static_assert(sizeof(FrameHeader) <= kFrameHeaderSize);

inline size_t frameBytes(uint32_t width, uint32_t height)
{
	return size_t(width) * height * 4;
}
inline size_t frameMemorySize(uint32_t width, uint32_t height)
{
	return kFrameHeaderSize + 3 * frameBytes(width, height);
}

} // namespace pm::viz::helper
