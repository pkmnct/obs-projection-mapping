// Listens for Pioneer Pro DJ Link players and prints the beats of the
// player the tempo input would follow. Runs without OBS.
//
//   prodj-probe [options]
//     --interface <ip>   only hear the network of this interface
//     --player <1-6>     follow this player instead of choosing
//     --virtual          join as virtual player 7 (status: master, on air)
//     --seconds <n>      stop after n seconds instead of on Enter
//
// It lists the network interfaces first, then prints one line per
// reported beat or tempo change, and the status once a second.

#include "plugin/tempo/prodj-listener.hpp"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>

using namespace pm::prodj;

static uint64_t nowNs()
{
	return (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(
		       std::chrono::steady_clock::now().time_since_epoch())
		.count();
}

int main(int argc, char **argv)
{
	ListenerConfig config;
	int seconds = 0;
	for (int i = 1; i < argc; ++i) {
		const bool hasValue = i + 1 < argc;
		if (!std::strcmp(argv[i], "--interface") && hasValue) {
			const auto ip = parseIp(argv[++i]);
			if (!ip) {
				std::fprintf(stderr, "not an IPv4 address: %s\n", argv[i]);
				return 2;
			}
			config.interfaceIp = *ip;
		} else if (!std::strcmp(argv[i], "--player") && hasValue) {
			config.player = std::atoi(argv[++i]);
		} else if (!std::strcmp(argv[i], "--virtual")) {
			config.virtualPlayer = true;
		} else if (!std::strcmp(argv[i], "--seconds") && hasValue) {
			seconds = std::atoi(argv[++i]);
		} else {
			std::fprintf(stderr, "usage: prodj-probe [--interface <ip>] [--player <1-6>] [--virtual] "
					     "[--seconds <n>]\n");
			return 2;
		}
	}

	std::printf("Interfaces:\n");
	for (const Interface &i : listInterfaces()) {
		std::printf("  %-15s /%-15s %s\n", formatIp(i.ip).c_str(), formatIp(i.mask).c_str(), i.name.c_str());
	}

	std::mutex printMutex;
	std::atomic<int> beats = 0;
	const uint64_t start = nowNs();
	Listener listener(nowNs, [&](const Event &e, uint64_t ns) {
		std::lock_guard lock(printMutex);
		if (e.beat) {
			++beats;
		}
		std::printf("%8.3f  player %d  %s  %s  beat %s  %s\n", (double)(ns - start) * 1e-9, e.player,
			    e.beat ? "BEAT  " : "status",
			    e.bpm ? (std::to_string(*e.bpm).substr(0, 7) + " BPM").c_str() : "no BPM",
			    e.beatInBar ? std::to_string(*e.beatInBar + 1).c_str() : "-", e.playing ? "" : "stopped");
		std::fflush(stdout);
	});
	if (!listener.start(config)) {
		std::fprintf(stderr, "could not listen: %s\n", listener.state().error.c_str());
		return 1;
	}
	std::printf("Listening%s. %s\n", config.virtualPlayer ? " as virtual player 7" : "",
		    seconds ? "" : "Press Enter to stop.");
	std::fflush(stdout);

	std::atomic<bool> done = false;
	std::thread status([&] {
		int elapsed = 0;
		while (!done) {
			std::this_thread::sleep_for(std::chrono::seconds(1));
			const ListenerState s = listener.state();
			std::lock_guard lock(printMutex);
			std::printf("-- following %d (%s) %s, %d device(s)%s%s\n", s.followed, s.model.c_str(),
				    reasonLabel(s.reason), s.devices, s.status ? ", status" : "",
				    s.error.empty() ? "" : (", " + s.error).c_str());
			std::fflush(stdout);
			if (seconds && ++elapsed >= seconds) {
				done = true;
			}
		}
	});
	if (!seconds) {
		std::string line;
		std::getline(std::cin, line);
		done = true;
	}
	status.join();
	listener.stop();
	std::printf("%d beat(s) reported\n", beats.load());
	return 0;
}
