#include "core/prodj.hpp"

#include <algorithm>
#include <cstring>

namespace pm::prodj {

namespace {

constexpr uint8_t kMagic[10] = {0x51, 0x73, 0x70, 0x74, 0x31, 0x57, 0x6d, 0x4a, 0x4f, 0x4c}; // "Qspt1WmJOL"

constexpr size_t kTypeOffset = 0x0a;

// Port 50000 packets carry the name one byte later than the others.
constexpr size_t kAnnounceNameOffset = 0x0c;
constexpr size_t kNameOffset = 0x0b;
constexpr size_t kNameLength = 20;
constexpr size_t kDeviceOffset = 0x21;

constexpr uint8_t kKeepAliveType = 0x06;
constexpr size_t kKeepAliveSize = 0x36;

constexpr uint8_t kBeatType = 0x28;
constexpr size_t kBeatSize = 0x60;

constexpr uint8_t kOnAirType = 0x03;
constexpr size_t kOnAirSize = 0x2d;

constexpr uint8_t kStatusType = 0x0a;
constexpr size_t kStatusMinSize = 0xd0; // the shortest, pre-nexus players

// Status flags at 0x89 (nexus and later).
constexpr uint8_t kFlagPlay = 0x40;
constexpr uint8_t kFlagMaster = 0x20;
constexpr uint8_t kFlagSync = 0x10;
constexpr uint8_t kFlagOnAir = 0x08;

uint16_t read16(const uint8_t *p)
{
	return (uint16_t)((p[0] << 8) | p[1]);
}

uint32_t read32(const uint8_t *p)
{
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

std::string readName(const uint8_t *p)
{
	size_t length = 0;
	while (length < kNameLength && p[length] != 0) {
		++length;
	}
	std::string name((const char *)p, length);
	// Models are ASCII; anything else is noise.
	for (char &c : name) {
		if ((unsigned char)c < 0x20 || (unsigned char)c > 0x7e) {
			c = '?';
		}
	}
	return name;
}

bool hasType(const uint8_t *data, size_t size, uint8_t type, size_t minSize)
{
	return size >= minSize && hasMagic(data, size) && data[kTypeOffset] == type;
}

double secondsBetween(uint64_t from, uint64_t to)
{
	return to >= from ? (double)(to - from) * 1e-9 : -(double)(from - to) * 1e-9;
}

bool within(uint64_t then, uint64_t ns, double seconds)
{
	return then != 0 && secondsBetween(then, ns) <= seconds;
}

} // namespace

double pitchMultiplier(uint32_t raw)
{
	return (double)raw / (double)0x100000;
}

double pitchPercent(double multiplier)
{
	return (multiplier - 1.0) * 100.0;
}

double effectiveBpm(double trackBpm, double multiplier)
{
	return trackBpm * multiplier;
}

bool isPlayer(int device)
{
	return device >= 1 && device <= kMaxPlayer;
}

// --- Packets -----------------------------------------------------------------

bool hasMagic(const uint8_t *data, size_t size)
{
	return data && size > kTypeOffset && std::memcmp(data, kMagic, sizeof kMagic) == 0;
}

std::optional<KeepAlive> parseKeepAlive(const uint8_t *data, size_t size)
{
	if (!hasType(data, size, kKeepAliveType, kKeepAliveSize)) {
		return std::nullopt;
	}
	KeepAlive k;
	k.name = readName(data + kAnnounceNameOffset);
	k.device = data[0x24];
	std::copy_n(data + 0x26, 6, k.mac.begin());
	k.ip = read32(data + 0x2c);
	return k;
}

std::optional<Beat> parseBeat(const uint8_t *data, size_t size)
{
	if (!hasType(data, size, kBeatType, kBeatSize)) {
		return std::nullopt;
	}
	Beat b;
	b.name = readName(data + kNameOffset);
	b.device = data[kDeviceOffset];
	b.nextBeatMs = read32(data + 0x24);
	b.pitch = pitchMultiplier(read32(data + 0x54));
	b.trackBpm = read16(data + 0x5a) / 100.0;
	b.beatInBar = data[0x5c];
	return b;
}

std::optional<OnAir> parseOnAir(const uint8_t *data, size_t size)
{
	if (!hasType(data, size, kOnAirType, kOnAirSize)) {
		return std::nullopt;
	}
	OnAir o;
	o.device = data[kDeviceOffset];
	for (size_t i = 0; i < 4; ++i) {
		o.onAir[i] = data[0x24 + i] != 0;
	}
	// Six-channel mixers (subtype 0x03) add F5 and F6 after five bytes of
	// padding. Unverified against a capture: the analysis's dump and its
	// length field disagree by a byte.
	if (data[0x20] == 0x03 && size >= 0x2f) {
		o.channels = 6;
		o.onAir[4] = data[0x2d] != 0;
		o.onAir[5] = data[0x2e] != 0;
	}
	return o;
}

std::optional<double> Status::bpm() const
{
	if (!trackBpm) {
		return std::nullopt;
	}
	return effectiveBpm(*trackBpm, pitch);
}

std::optional<Status> parseStatus(const uint8_t *data, size_t size)
{
	if (!hasType(data, size, kStatusType, kStatusMinSize)) {
		return std::nullopt;
	}
	Status s;
	s.name = readName(data + kNameOffset);
	s.device = data[kDeviceOffset];
	const uint8_t playState = data[0x7b];
	const uint8_t flags = data[0x89];
	s.hasFlags = flags != 0;
	if (s.hasFlags) {
		s.playing = (flags & kFlagPlay) != 0;
		s.master = (flags & kFlagMaster) != 0;
		s.sync = (flags & kFlagSync) != 0;
		s.onAir = (flags & kFlagOnAir) != 0;
	} else {
		// Playing, looping, cue play, emergency loop.
		s.playing = playState == 0x03 || playState == 0x04 || playState == 0x07 || playState == 0x12;
	}
	s.pitch = pitchMultiplier(read32(data + 0x8c));
	const uint16_t bpm = read16(data + 0x92);
	if (bpm != 0xffff && bpm != 0) {
		s.trackBpm = bpm / 100.0;
	}
	s.beatInBar = data[0xa6];
	return s;
}

std::vector<uint8_t> makeKeepAlive(int device, std::string_view name, const std::array<uint8_t, 6> &mac,
				   uint32_t ip)
{
	std::vector<uint8_t> p(kKeepAliveSize, 0);
	std::copy(std::begin(kMagic), std::end(kMagic), p.begin());
	p[kTypeOffset] = kKeepAliveType;
	std::copy_n(name.data(), std::min(name.size(), kNameLength - 1), p.begin() + kAnnounceNameOffset);
	p[0x20] = 0x01;
	p[0x21] = 0x02; // a CDJ
	p[0x22] = 0x00;
	p[0x23] = (uint8_t)kKeepAliveSize;
	p[0x24] = (uint8_t)device;
	p[0x25] = 0x01;
	std::copy(mac.begin(), mac.end(), p.begin() + 0x26);
	p[0x2c] = (uint8_t)(ip >> 24);
	p[0x2d] = (uint8_t)(ip >> 16);
	p[0x2e] = (uint8_t)(ip >> 8);
	p[0x2f] = (uint8_t)ip;
	p[0x30] = 0x01; // devices seen; players don't seem to check it
	p[0x34] = 0x01;
	return p;
}

// --- Following -----------------------------------------------------------------

const char *reasonLabel(Reason reason)
{
	switch (reason) {
	case Reason::None:
		return "";
	case Reason::Fixed:
		return "chosen";
	case Reason::Master:
		return "master";
	case Reason::OnAir:
		return "on air";
	case Reason::Playing:
		return "playing";
	}
	return "";
}

void Network::seen(int device, uint64_t ns)
{
	auto it = std::find_if(devices_.begin(), devices_.end(), [&](const Device &d) { return d.number == device; });
	if (it == devices_.end()) {
		devices_.push_back({device, ns});
	} else {
		it->lastSeenNs = std::max(it->lastSeenNs, ns);
	}
}

Player &Network::touch(int number, std::string_view model, uint64_t ns)
{
	Player &p = players_[(size_t)number - 1];
	p.number = number;
	if (!model.empty()) {
		p.model = model;
	}
	p.lastSeenNs = std::max(p.lastSeenNs, ns);
	return p;
}

std::optional<Event> Network::receive(uint16_t port, const uint8_t *data, size_t size, uint64_t ns)
{
	if (!hasMagic(data, size)) {
		return std::nullopt;
	}

	if (port == kAnnouncePort) {
		if (const auto k = parseKeepAlive(data, size)) {
			seen(k->device, ns);
			if (isPlayer(k->device)) {
				touch(k->device, k->name, ns);
			}
		}
		return std::nullopt;
	}

	if (port == kBeatPort) {
		if (const auto o = parseOnAir(data, size)) {
			seen(o->device, ns);
			for (int i = 0; i < o->channels; ++i) {
				Player &p = players_[(size_t)i];
				p.mixerOnAir = o->onAir[(size_t)i];
				p.lastOnAirNs = ns;
			}
			return std::nullopt;
		}
		const auto b = parseBeat(data, size);
		if (!b) {
			return std::nullopt;
		}
		seen(b->device, ns);
		if (!isPlayer(b->device)) {
			return std::nullopt; // the mixer's metronome, rekordbox
		}
		Player &p = touch(b->device, b->name, ns);
		p.lastBeatNs = ns;
		p.trackBpm = b->trackBpm;
		p.pitch = b->pitch;
		if (followed(ns) != b->device) {
			return std::nullopt;
		}
		Event e;
		e.player = b->device;
		if (b->trackBpm > 0.0) {
			e.bpm = b->bpm();
		}
		e.beat = true;
		if (b->beatInBar >= 1 && b->beatInBar <= 4) {
			e.beatInBar = b->beatInBar - 1;
		}
		return e;
	}

	if (port == kStatusPort) {
		const auto s = parseStatus(data, size);
		if (!s) {
			return std::nullopt;
		}
		seen(s->device, ns);
		if (!isPlayer(s->device)) {
			return std::nullopt;
		}
		lastStatusNs_ = ns;
		Player &p = touch(s->device, s->name, ns);
		const bool wasPlaying = within(p.lastStatusNs, ns, kStatusTimeoutSeconds) && p.statusPlaying;
		p.lastStatusNs = ns;
		p.statusPlaying = s->playing;
		p.master = s->master;
		p.onAir = s->onAir;
		if (s->trackBpm) {
			p.trackBpm = *s->trackBpm;
			p.pitch = s->pitch;
		}
		if (followed(ns) != s->device) {
			return std::nullopt;
		}
		// Between beats: tempo changes while it plays, and the moment it
		// stops. Nothing more while stopped, so other inputs can take over.
		if (!s->playing && !wasPlaying) {
			return std::nullopt;
		}
		Event e;
		e.player = s->device;
		e.bpm = s->bpm();
		e.playing = s->playing;
		return e;
	}
	return std::nullopt;
}

bool Network::playing(const Player &p, uint64_t ns) const
{
	// Status says so as soon as it stops; beats only stop coming.
	if (within(p.lastStatusNs, ns, kStatusTimeoutSeconds)) {
		return p.statusPlaying;
	}
	return within(p.lastBeatNs, ns, kBeatTimeoutSeconds);
}

int Network::rank(const Player &p, uint64_t ns, Reason *reason) const
{
	*reason = Reason::None;
	if (p.number == 0 || !within(p.lastSeenNs, ns, kGoneSeconds)) {
		return 0;
	}
	const bool hasStatus = within(p.lastStatusNs, ns, kStatusTimeoutSeconds);
	const bool master = hasStatus && p.master;
	const bool onAir = (hasStatus && p.onAir) || (within(p.lastOnAirNs, ns, kGoneSeconds) && p.mixerOnAir);
	const bool plays = playing(p, ns);
	if (master && plays) {
		*reason = Reason::Master;
		return 4;
	}
	if (onAir && plays) {
		*reason = Reason::OnAir;
		return 3;
	}
	if (plays) {
		*reason = Reason::Playing;
		return 2;
	}
	if (master) {
		// A stopped master: its stop is still worth reporting.
		*reason = Reason::Master;
		return 1;
	}
	return 0;
}

int Network::followed(uint64_t ns, Reason *reason)
{
	if (fixed_) {
		followed_ = *fixed_;
		if (reason) {
			*reason = Reason::Fixed;
		}
		return followed_;
	}

	int best = 0;
	int bestRank = 0;
	Reason bestReason = Reason::None;
	for (const Player &p : players_) {
		Reason r;
		const int rk = rank(p, ns, &r);
		// Ties keep the current player, else the lowest number.
		if (rk > bestRank || (rk > 0 && rk == bestRank && p.number == followed_)) {
			best = p.number;
			bestRank = rk;
			bestReason = r;
		}
	}
	followed_ = best;
	if (reason) {
		*reason = bestReason;
	}
	return best;
}

const Player *Network::player(int number) const
{
	if (!isPlayer(number) || players_[(size_t)number - 1].number == 0) {
		return nullptr;
	}
	return &players_[(size_t)number - 1];
}

int Network::deviceCount(uint64_t ns) const
{
	return (int)std::count_if(devices_.begin(), devices_.end(),
				  [&](const Device &d) { return within(d.lastSeenNs, ns, kGoneSeconds); });
}

bool Network::hasStatus(uint64_t ns) const
{
	return within(lastStatusNs_, ns, kStatusTimeoutSeconds);
}

void Network::clear()
{
	players_ = {};
	devices_.clear();
	followed_ = 0;
	lastStatusNs_ = 0;
}

} // namespace pm::prodj
