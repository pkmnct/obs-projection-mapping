#pragma once

// Pro DJ Link on the network: a UDP listener thread over core/prodj.hpp.
// Hears keep-alives (50000) and beats (50001) as broadcasts, so it runs
// beside rekordbox without joining the network. As an opt-in virtual player
// it also broadcasts keep-alives and receives CDJ status (50002), which says
// which player is the tempo master.
//
// Sockets are Winsock or BSD; no OBS or Qt, so prodj-probe uses it too.

#include "core/prodj.hpp"

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace pm::prodj {

// --- Network interfaces --------------------------------------------------------

struct Interface {
	std::string name;
	uint32_t ip = 0;   // host order
	uint32_t mask = 0; // host order
	std::array<uint8_t, 6> mac{};

	uint32_t broadcast() const { return ip | ~mask; }
	bool contains(uint32_t address) const { return (address & mask) == (ip & mask); }
};

// Up IPv4 interfaces, loopback left out.
std::vector<Interface> listInterfaces();

std::string formatIp(uint32_t ip);
// Dotted IPv4; nullopt for anything else (including empty).
std::optional<uint32_t> parseIp(const std::string &text);

// --- Listener ------------------------------------------------------------------

struct ListenerConfig {
	uint32_t interfaceIp = 0;  // 0 = any interface
	std::optional<int> player; // a fixed player 1-6, else auto
	bool virtualPlayer = false;
	int virtualNumber = 7; // past the six players a CDJ-3000 network can have
	std::string virtualName = "OBS VJ";
};

struct ListenerState {
	bool running = false;
	std::string error; // why it couldn't start, or the last socket error
	int followed = 0;
	Reason reason = Reason::None;
	std::string model;
	std::optional<double> bpm; // the followed player's effective tempo
	bool playing = false;
	int devices = 0;
	bool status = false;    // status packets are arriving
	bool announcing = false; // keep-alives are going out
	std::string interfaceName; // where the virtual player announces itself
};

class Listener {
public:
	using Clock = std::function<uint64_t()>;
	// On the listener thread, for packets from the followed player.
	using Callback = std::function<void(const Event &event, uint64_t ns)>;

	// How long the thread waits for packets before checking for stop().
	static constexpr int kPollMs = 100;
	static constexpr double kKeepAliveSeconds = 1.5;

	Listener(Clock clock, Callback callback);
	~Listener();

	Listener(const Listener &) = delete;
	Listener &operator=(const Listener &) = delete;

	// Opens the sockets and starts the thread. False if a port couldn't be
	// opened (state().error says why).
	bool start(const ListenerConfig &config);
	// Returns once the thread has ended (within about kPollMs).
	void stop();

	ListenerState state() const;

private:
	struct Sockets;

	void run();
	void receive(int index, uint16_t port);
	void announce(uint64_t ns);
	void setError(const std::string &error);

	Clock clock_;
	Callback callback_;
	ListenerConfig config_;
	std::vector<Interface> interfaces_;

	std::unique_ptr<Sockets> sockets_;
	std::thread thread_;
	std::atomic<bool> stopping_ = false;

	mutable std::mutex mutex_;
	Network network_;
	std::string error_;
	bool running_ = false;
	std::optional<Interface> announceOn_;
	std::vector<uint8_t> keepAlive_;
	uint64_t lastAnnounceNs_ = 0;
};

} // namespace pm::prodj
