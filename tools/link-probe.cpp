// Joins the Ableton Link session and prints what the Link tempo input would
// report, and the tempo engine following it. Runs without OBS.
//
//   link-probe                    follow the session
//   link-probe --tempo 128        be a peer that sets the session to 128 BPM
//   link-probe ... --seconds 10   quit after 10 seconds (default: on Enter)

#include "plugin/tempo/link-session.hpp"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>

using namespace pm::tempo;

static uint64_t nowNs()
{
	return (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(
		       std::chrono::steady_clock::now().time_since_epoch())
		.count();
}

int main(int argc, char **argv)
{
	double tempo = 0.0;
	double seconds = 0.0;
	for (int i = 1; i + 1 < argc; i += 2) {
		if (std::strcmp(argv[i], "--tempo") == 0) {
			tempo = std::atof(argv[i + 1]);
		} else if (std::strcmp(argv[i], "--seconds") == 0) {
			seconds = std::atof(argv[i + 1]);
		}
	}

	std::mutex mutex;
	Engine engine;
	int observations = 0;
	LinkSession session(nowNs, [] { return kDefaultQuantum; },
			    [&](const LinkState &state) {
				    if (auto o = linkObservation(state)) {
					    std::lock_guard lock(mutex);
					    engine.observe(Source::AbletonLink, *o);
					    ++observations;
				    }
			    });
	session.start(false);
	if (tempo > 0.0) {
		session.requestTempo(tempo);
		std::printf("Peer: asking the session for %.2f BPM\n", tempo);
	}
	std::fflush(stdout);

	std::atomic<bool> quit{false};
	std::thread printer([&] {
		const auto started = std::chrono::steady_clock::now();
		while (true) {
			std::this_thread::sleep_for(std::chrono::milliseconds(500));
			const double elapsed =
				std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
			if (seconds > 0.0 && elapsed >= seconds) {
				return;
			}
			if (quit) {
				return;
			}
			const LinkState s = session.state();
			std::lock_guard lock(mutex);
			const Snapshot snap = engine.snapshot(nowNs());
			std::printf("%5.1fs  peers %d  link %.2f BPM beat %8.3f  |  %d observations  engine: %s %.2f "
				    "BPM beat %8.3f (bar %lld, beat %d)%s\n",
				    elapsed, s.peers, s.bpm, s.beat, observations, sourceLabel(snap.source), snap.bpm,
				    snap.beat, (long long)snap.bar() + 1, snap.beatInBar() + 1,
				    s.rejoins ? ("  rejoins " + std::to_string(s.rejoins)).c_str() : "");
			std::fflush(stdout);
		}
	});
	if (seconds > 0.0) {
		printer.join();
	} else {
		std::printf("Press Enter to quit.\n");
		std::string line;
		std::getline(std::cin, line);
		quit = true;
		printer.join();
	}
	session.stop();
	return 0;
}
