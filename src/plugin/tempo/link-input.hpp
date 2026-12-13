#pragma once

// Ableton Link as a tempo input. While the session has other peers it
// reports their tempo and the exact beat at the plugin's quantum about 100
// times a second; alone, it reports nothing and the clock falls back.
//
// Settings (tempo.json, "ableton_link"):
//   enabled          join the session (default on)
//   start_stop_sync  follow the session's play state (default off)
//   send_tempo       a tempo set or tapped here while the internal tempo
//                    drives the clock is sent to the session (default on)

#include "plugin/tempo/link-session.hpp"
#include "plugin/tempo/tempo-service.hpp"

#include <atomic>
#include <memory>
#include <optional>

namespace pm::tempo {

class LinkInput : public TempoInput {
public:
	LinkInput();
	~LinkInput() override;

	Source source() const override { return Source::AbletonLink; }
	void start(obs_data_t *settings) override;
	void stop() override;
	void update(obs_data_t *settings) override;
	std::string statusText() const override;
	QWidget *createSettingsWidget(obs_data_t *settings, QWidget *parent) override;

private:
	// The session's thread.
	void onPoll(const LinkState &state);

	std::unique_ptr<LinkSession> session_;
	std::atomic<bool> sendTempo_{true};

	// Read by statusText on any thread.
	std::atomic<bool> enabled_{false};
	std::atomic<int> peers_{0};
	std::atomic<double> bpm_{0.0};

	// Tempo leading, on the session's thread: the internal tempo last poll
	// and whether it drove the clock.
	std::optional<double> lastInternalBpm_;
	bool internalDrove_ = false;

	// Rejoins seen, on the session's thread, and whether peers have been
	// there since the last one: only a rejoin after losing peers is logged.
	int rejoins_ = 0;
	bool hadPeers_ = false;
};

} // namespace pm::tempo
