#include "plugin/tempo/link-session.hpp"

#include <ableton/Link.hpp>

#include <chrono>

namespace pm::tempo {

std::optional<Observation> linkObservation(const LinkState &state)
{
	if (state.peers <= 0 || state.bpm <= 0.0) {
		return std::nullopt;
	}
	Observation o;
	o.ns = state.ns;
	o.bpm = state.bpm;
	o.timelineBeat = state.beat;
	o.playing = state.playing;
	return o;
}

LinkSession::LinkSession(Clock now, Quantum quantum, PollCallback onPoll)
	: now_(std::move(now)),
	  quantum_(std::move(quantum)),
	  onPoll_(std::move(onPoll))
{
}

LinkSession::~LinkSession()
{
	stop();
}

void LinkSession::start(bool startStopSync)
{
	stop();
	link_ = std::make_unique<ableton::Link>(kDefaultBpm);
	link_->enableStartStopSync(startStopSync);
	link_->enable(true);
	{
		std::lock_guard lock(mutex_);
		stopping_ = false;
		requestedBpm_.reset();
	}
	aloneSinceNs_ = 0;
	rejoins_ = 0;
	thread_ = std::thread([this] { run(); });
}

void LinkSession::stop()
{
	if (!link_) {
		return;
	}
	{
		std::lock_guard lock(mutex_);
		stopping_ = true;
	}
	wake_.notify_all();
	if (thread_.joinable()) {
		thread_.join();
	}
	link_->enable(false);
	link_.reset();
	std::lock_guard lock(stateMutex_);
	state_ = {};
}

void LinkSession::setStartStopSync(bool startStopSync)
{
	if (link_) {
		link_->enableStartStopSync(startStopSync);
	}
}

void LinkSession::requestTempo(double bpm)
{
	{
		std::lock_guard lock(mutex_);
		requestedBpm_ = clampBpm(bpm);
	}
	wake_.notify_all();
}

LinkState LinkSession::state() const
{
	std::lock_guard lock(stateMutex_);
	return state_;
}

LinkState LinkSession::read()
{
	// Map Link's clock to ours: read it between two readings of ours and
	// take the midpoint. Both are monotonic, so a fresh pair each poll
	// keeps them together without tracking drift.
	const uint64_t before = now_();
	const std::chrono::microseconds linkTime = link_->clock().micros();
	const uint64_t after = now_();

	const ableton::Link::SessionState session = link_->captureAppSessionState();
	LinkState s;
	s.ns = before + (after - before) / 2;
	s.peers = (int)link_->numPeers();
	s.bpm = session.tempo();
	s.quantum = quantum_ ? quantum_() : kDefaultQuantum;
	s.beat = session.beatAtTime(linkTime, (double)s.quantum);
	s.playing = !link_->isStartStopSyncEnabled() || session.isPlaying();
	s.rejoins = rejoins_;
	return s;
}

void LinkSession::rejoinIfAlone(LinkState &s)
{
	if (s.peers > 0) {
		aloneSinceNs_ = 0;
		return;
	}
	if (aloneSinceNs_ == 0) {
		aloneSinceNs_ = s.ns;
		return;
	}
	if (s.ns - aloneSinceNs_ < (uint64_t)kRejoinAfterSeconds * 1000000000ull) {
		return;
	}
	// The tempo and timeline are the app's own while alone, so they carry
	// over.
	link_->enable(false);
	link_->enable(true);
	s.rejoins = ++rejoins_;
	aloneSinceNs_ = s.ns;
}

void LinkSession::run()
{
	std::unique_lock lock(mutex_);
	while (!stopping_) {
		if (requestedBpm_) {
			const double bpm = *requestedBpm_;
			requestedBpm_.reset();
			lock.unlock();
			ableton::Link::SessionState session = link_->captureAppSessionState();
			session.setTempo(bpm, link_->clock().micros());
			link_->commitAppSessionState(session);
			lock.lock();
			continue;
		}
		lock.unlock();
		LinkState s = read();
		rejoinIfAlone(s);
		{
			std::lock_guard stateLock(stateMutex_);
			state_ = s;
		}
		if (onPoll_) {
			onPoll_(s);
		}
		lock.lock();
		wake_.wait_for(lock, std::chrono::milliseconds(kPollMs),
			       [this] { return stopping_ || requestedBpm_.has_value(); });
	}
}

} // namespace pm::tempo
