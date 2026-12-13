#pragma once

// Pioneer Pro DJ Link: packet parsing and the choice of which player to
// follow. Layouts follow Deep Symmetry's "DJ Link Ecosystem Analysis"
// (https://djl-analysis.deepsymmetry.org). Every packet starts with the
// magic "Qspt1WmJOL" and a type byte at 0x0a; numbers are big-endian.
//
//   UDP 50000  keep-alive (0x06), broadcast by every device: number, model,
//              MAC and IP
//   UDP 50001  beat (0x28), broadcast by a playing player on every beat:
//              track BPM, pitch, beat within the bar; channels on air
//              (0x03), broadcast by a DJM
//   UDP 50002  CDJ status (0x0a): play, master, sync and on-air flags. Sent
//              only to devices that announce themselves (a virtual player)
//
// Players are numbered 1-6 (CDJ-3000; older players 1-4). The mixer is
// 0x21 and rekordbox 0x11 and up; neither is a player to follow.
//
// No OBS, Qt or socket dependency.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace pm::prodj {

constexpr uint16_t kAnnouncePort = 50000;
constexpr uint16_t kBeatPort = 50001;
constexpr uint16_t kStatusPort = 50002;

constexpr int kMaxPlayer = 6;
constexpr int kMixerNumber = 0x21;

// Pitch 0x100000 is +0%: the multiplier is raw / 0x100000 (0 = -100%,
// 0x200000 = +100%).
double pitchMultiplier(uint32_t raw);
// Pitch as a percentage, +0.0 for normal speed.
double pitchPercent(double multiplier);
// What the decks play at: the track's BPM times the pitch.
double effectiveBpm(double trackBpm, double multiplier);

bool isPlayer(int device);

// --- Packets -----------------------------------------------------------------

struct KeepAlive {
	int device = 0;
	std::string name; // model, e.g. "CDJ-3000"
	std::array<uint8_t, 6> mac{};
	uint32_t ip = 0; // host order
};

struct Beat {
	int device = 0;
	std::string name;
	double trackBpm = 0.0;  // the track's own tempo
	double pitch = 1.0;     // multiplier
	int beatInBar = 0;      // 1-4; meaningful with a beat grid
	uint32_t nextBeatMs = 0; // at +0% pitch; 0xffffffff past the track's end

	double bpm() const { return effectiveBpm(trackBpm, pitch); }
};

struct OnAir {
	int device = 0; // the mixer
	int channels = 4; // 4 or 6
	std::array<bool, kMaxPlayer> onAir{};
};

struct Status {
	int device = 0;
	std::string name;
	std::optional<double> trackBpm; // none without a track
	double pitch = 1.0;             // effective pitch (Pitch1)
	int beatInBar = 0;              // 1-4, 0 without a grid
	bool playing = false;
	bool master = false;
	bool sync = false;
	bool onAir = false;
	bool hasFlags = false; // nexus and later; older players report only play state

	std::optional<double> bpm() const;
};

bool hasMagic(const uint8_t *data, size_t size);

std::optional<KeepAlive> parseKeepAlive(const uint8_t *data, size_t size);
std::optional<Beat> parseBeat(const uint8_t *data, size_t size);
std::optional<OnAir> parseOnAir(const uint8_t *data, size_t size);
std::optional<Status> parseStatus(const uint8_t *data, size_t size);

// The keep-alive a virtual player broadcasts to port 50000 about every 1.5
// seconds, so players send it their status. `ip` in host order.
std::vector<uint8_t> makeKeepAlive(int device, std::string_view name, const std::array<uint8_t, 6> &mac,
				   uint32_t ip);

// --- Following -----------------------------------------------------------------

enum class Reason {
	None,
	Fixed,   // the player chosen in settings
	Master,  // the tempo master (needs status packets)
	OnAir,   // its channel fader is up, and it plays
	Playing, // it plays (sends beats)
};

const char *reasonLabel(Reason reason);

struct Player {
	int number = 0;
	std::string model;
	uint64_t lastSeenNs = 0;   // any packet
	uint64_t lastBeatNs = 0;   // beat packet
	uint64_t lastStatusNs = 0; // status packet
	uint64_t lastOnAirNs = 0;  // mixer's on-air report naming this channel
	double trackBpm = 0.0;
	double pitch = 1.0;
	bool statusPlaying = false;
	bool master = false;
	bool onAir = false;      // from status
	bool mixerOnAir = false; // from the mixer
};

// What to tell the tempo engine about the followed player.
struct Event {
	int player = 0;
	std::optional<double> bpm; // effective; none without a track
	bool beat = false;
	std::optional<int> beatInBar; // 0-based
	bool playing = true;
};

class Network {
public:
	// Silence after which a device is gone (a CDJ keeps alive every 2 s).
	static constexpr double kGoneSeconds = 5.0;
	// A player that sent no beat for this long has stopped (20 BPM is 3 s
	// a beat, but decks rarely play that slowly).
	static constexpr double kBeatTimeoutSeconds = 2.0;
	// Status packets arrive about every 200 ms.
	static constexpr double kStatusTimeoutSeconds = 1.0;

	// A player number 1-6 to follow whatever it does, or none for auto.
	void setFixedPlayer(std::optional<int> player) { fixed_ = player; }
	std::optional<int> fixedPlayer() const { return fixed_; }

	// A packet arrived on `port` at `ns`. Returns what to report when it
	// comes from the followed player.
	std::optional<Event> receive(uint16_t port, const uint8_t *data, size_t size, uint64_t ns);

	// The player to follow now, and why. Sticks with the current one while
	// it stays in the same priority tier.
	int followed(uint64_t ns, Reason *reason = nullptr);
	bool playing(const Player &player, uint64_t ns) const;
	const Player *player(int number) const;
	// Devices of any kind heard from recently (players, mixer, rekordbox).
	int deviceCount(uint64_t ns) const;
	// Status packets reached us (we joined as a virtual player).
	bool hasStatus(uint64_t ns) const;

	void clear();

private:
	void seen(int device, uint64_t ns);
	Player &touch(int number, std::string_view model, uint64_t ns);
	int rank(const Player &player, uint64_t ns, Reason *reason) const;

	std::optional<int> fixed_;
	std::array<Player, kMaxPlayer> players_{};
	struct Device {
		int number = 0;
		uint64_t lastSeenNs = 0;
	};
	std::vector<Device> devices_;
	int followed_ = 0;
	uint64_t lastStatusNs_ = 0;
};

} // namespace pm::prodj
