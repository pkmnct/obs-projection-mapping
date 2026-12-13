#pragma once

#include "core/midi.hpp"
#include "plugin/midi/midi-input.hpp"

#include <QObject>
#include <QString>
#include <QStringList>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

class QTimer;

namespace pm {

class ChannelManager;

// Applies MIDI to the mixer. Owns the per-machine MIDI config, the input
// ports, MIDI learn, soft takeover and the monitor. UI-thread only, except
// that messages are queued from the MIDI thread and drained here.
class MidiRouter : public QObject {
	Q_OBJECT

public:
	explicit MidiRouter(ChannelManager *mixer, QObject *parent = nullptr);
	~MidiRouter() override;

	// Loads midi.json from the module config folder. Without one, the first
	// built-in profile matching a connected controller is used.
	void load();
	void save();
	void shutdown();

	const midi::MidiConfig &config() const { return config_; }
	// Replaces the config (the MIDI dialog), reopens ports and saves.
	void setConfig(midi::MidiConfig config);
	void setProfile(const midi::Profile &profile);

	struct ProfileFile {
		QString path;
		midi::Profile profile;
		bool builtIn = false;
	};
	std::vector<ProfileFile> profiles() const;
	bool exportProfile(const midi::Profile &profile, const QString &path, QString *error) const;
	std::optional<midi::Profile> importProfile(const QString &path, QString *error) const;

	// --- Ports ------------------------------------------------------------

	std::vector<midi::PortStatus> ports() const;
	QString backendName() const;
	// True if a message arrived on the port in the last half second.
	bool recentlyActive(const std::string &port) const;

	// --- Learn ------------------------------------------------------------

	// The next control moved is bound to the target (Esc cancels).
	void startLearn(const midi::Target &target);
	void cancelLearn();
	bool learning() const { return learning_.has_value(); }
	std::optional<midi::Target> learnTarget() const { return learning_; }
	void forget(const midi::Target &target);

	// "F3 · CC 3 ch1" for the controls driving a target, or empty.
	QString bindingLabel(const midi::Target &target) const;
	QString addressLabel(const midi::Address &address) const;

	// --- Strips and banks ---------------------------------------------------

	int stripCount() const { return (int)config_.profile.strips.size(); }
	// The strip driving a channel in the current bank, or -1.
	int stripForChannel(int channel) const;
	void linkStrip(int strip, int channel); // 0 unlinks
	int bank() const { return config_.bank; }
	void setBank(int bank);

	// Where the hardware is while it waits to pick up a target that was
	// changed from elsewhere (target units), if it is waiting.
	std::optional<double> pickup(const midi::Target &target) const;

	// --- Monitor ------------------------------------------------------------

	const QStringList &monitor() const { return monitor_; }

signals:
	void configChanged();
	void learnChanged();
	void learned(const QString &description);
	void monitorChanged();
	void portsChanged();
	void laneSelected(int channel);

private:
	struct Queued {
		std::string port;
		midi::Message message;
		uint64_t ns = 0; // when it arrived, so taps keep their timing through the queue
	};

	void syncPorts();
	void queueMessage(const std::string &port, const midi::Message &message); // MIDI thread
	void drain();
	void learnFrom(const midi::Message &message);
	void apply(const midi::Resolved &resolved, const midi::Message &message, QString *what);
	std::optional<double> currentValue(const midi::Target &target) const;
	void setValue(const midi::Target &target, double value);
	void trigger(const midi::Target &target);
	uint64_t messageNs_ = 0; // arrival of the message being applied
	std::pair<double, double> range(const midi::Resolved &resolved) const;
	void edited();

	ChannelManager *mixer_;
	midi::MidiConfig config_;
	std::unique_ptr<midi::MidiInput> input_;
	midi::SoftTakeover soft_;
	std::optional<midi::Target> learning_;
	QStringList monitor_;
	QTimer *saveTimer_;

	std::mutex queueMutex_;
	std::vector<Queued> queue_;
	std::atomic<bool> drainQueued_ = false;
	std::atomic<bool> shuttingDown_ = false;
	std::map<std::string, std::chrono::steady_clock::time_point> activity_;
};

} // namespace pm
