#pragma once

// Pioneer Pro DJ Link as a tempo input: follows one player's beats (the
// master, else the on-air deck, else a playing one, or a chosen player).
//
// Settings (its object in tempo.json):
//   enabled         bool, off by default (listening opens UDP ports, which
//                   makes the Windows firewall ask)
//   interface       IPv4 address of the DJ network's interface; "" = any
//   player          0 = auto, 1-6 = always follow that player
//   virtual_player  join the network as player 7 to receive status packets,
//                   which say which deck is master and which is on air

#include "plugin/tempo/prodj-listener.hpp"
#include "plugin/tempo/tempo-service.hpp"

#include <atomic>

namespace pm::tempo {

class ProDjInput : public TempoInput {
public:
	ProDjInput();
	~ProDjInput() override;

	Source source() const override { return Source::ProDjLink; }
	void start(obs_data_t *settings) override;
	void stop() override;
	std::string statusText() const override;
	QWidget *createSettingsWidget(obs_data_t *settings, QWidget *parent) override;

private:
	prodj::Listener listener_;
	std::atomic<bool> enabled_ = false;
	std::atomic<bool> virtualPlayer_ = false;
};

} // namespace pm::tempo
