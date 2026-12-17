#pragma once

// An Ableton Link session: joins it, and about 100 times a second reads the
// peers, tempo and beat, mapped from Link's clock to the caller's. No OBS or
// Qt, so link-probe runs it on its own; the Link tempo input (link-input.*)
// feeds it into the tempo service.

#include "core/tempo.hpp"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

namespace ableton {
class Link;
}

namespace pm::tempo {

// One reading of the session.
struct LinkState {
	uint64_t ns = 0;      // when, in the caller's clock
	int peers = 0;        // other apps in the session
	double bpm = 0.0;
	double beat = 0.0;    // the session's beat at `ns` for `quantum`
	int quantum = kDefaultQuantum;
	bool playing = true;  // with start/stop sync; otherwise always true
	int rejoins = 0;      // times the session was left and rejoined while alone
};

// What to report for a reading: tempo and the exact beat, while there is
// someone to follow. Alone in the session Link only echoes our own tempo,
// so it reports nothing and the engine falls back.
std::optional<Observation> linkObservation(const LinkState &state);

class LinkSession {
public:
	// `now`: the caller's monotonic clock in nanoseconds. `quantum`: beats
	// per bar to read the beat at. `onPoll`: every reading, on the session's
	// thread.
	using Clock = std::function<uint64_t()>;
	using Quantum = std::function<int()>;
	using PollCallback = std::function<void(const LinkState &)>;

	static constexpr int kPollMs = 10;
	// Alone this long, the session is left and joined again. Link finds
	// peers by itself, but a session has been seen to stay alone beside a
	// peer on the same network until rejoined; alone, rejoining costs
	// nothing.
	static constexpr int kRejoinAfterSeconds = 10;

	LinkSession(Clock now, Quantum quantum, PollCallback onPoll);
	~LinkSession();

	LinkSession(const LinkSession &) = delete;
	LinkSession &operator=(const LinkSession &) = delete;

	// Joins the session and starts polling; `startStopSync` shares play
	// state with peers that also have it on.
	void start(bool startStopSync);
	void stop();
	bool running() const { return link_ != nullptr; }
	// Changes start/stop sync while running.
	void setStartStopSync(bool startStopSync);

	// Asks the session for a tempo (we lead). Any thread.
	void requestTempo(double bpm);

	// The last reading. Any thread.
	LinkState state() const;

private:
	void run();
	LinkState read();
	void rejoinIfAlone(LinkState &s);

	Clock now_;
	Quantum quantum_;
	PollCallback onPoll_;

	std::unique_ptr<ableton::Link> link_;
	std::thread thread_;
	std::mutex mutex_; // stop flag, requested tempo
	std::condition_variable wake_;
	bool stopping_ = false;
	std::optional<double> requestedBpm_;
	uint64_t aloneSinceNs_ = 0; // 0 while peers are there; session thread only
	int rejoins_ = 0;

	mutable std::mutex stateMutex_;
	LinkState state_;
};

} // namespace pm::tempo
