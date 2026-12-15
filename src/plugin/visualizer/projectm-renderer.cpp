#include "plugin/visualizer/projectm-renderer.hpp"

#include <obs-module.h>
#include <util/platform.h>

#ifdef _WIN32

#include "plugin/visualizer/helper-protocol.hpp"

#include <windows.h>
// After windows.h.
#include <wtsapi32.h>

#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <iterator>
#include <mutex>
#include <optional>
#include <thread>

namespace pm::viz {

namespace hp = helper;

namespace {

constexpr const char *kLog = "[projection-mapping] milkdrop:";

std::mutex dumpMutex;
std::string dumpFolder;

std::string exitText(DWORD code)
{
	char text[32];
	std::snprintf(text, sizeof text, "0x%08lX", code);
	return text;
}

// Exit codes of a helper that ended without a crash: a clean stop, or one
// it reported itself (it can't start, a broken stream).
bool expectedExit(DWORD code)
{
	return code == 0 || code == 1 || code == 2 || code == hp::kExitAfterCrash;
}

// Whether this Windows session is losing its display. When a Remote
// Desktop session disconnects, AMD's driver crashes in the middle of draw
// calls (an access violation in atio6axx.dll, in every renderer at once):
// that is no preset's fault. The crash can come a moment before the session
// says so, hence the wait.
bool sessionDisconnecting()
{
	for (int i = 0; i < 15; ++i) {
		WTS_CONNECTSTATE_CLASS *state = nullptr;
		DWORD bytes = 0;
		if (WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE, WTS_CURRENT_SESSION, WTSConnectState,
						reinterpret_cast<LPWSTR *>(&state), &bytes)) {
			const bool active = *state == WTSActive;
			WTSFreeMemory(state);
			if (!active) {
				return true;
			}
		}
		Sleep(100);
	}
	return false;
}

const char *kNotBlamed = "not blocking '%s': it crashed while the Remote Desktop session disconnected, which "
			 "crashes the graphics driver";

std::wstring helperPath()
{
	HMODULE module = nullptr;
	GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
			   reinterpret_cast<LPCWSTR>(&helperPath), &module);
	wchar_t path[MAX_PATH * 2] = {};
	const DWORD n = GetModuleFileNameW(module, path, (DWORD)std::size(path));
	std::wstring dir(path, n);
	dir.erase(dir.find_last_of(L"\\/") + 1);
	return dir + L"pm-milkdrop-helper.exe";
}

// Helpers die with OBS, however OBS ends.
HANDLE helperJob()
{
	static HANDLE job = [] {
		HANDLE h = CreateJobObjectW(nullptr, nullptr);
		JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {};
		limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
		if (h) {
			SetInformationJobObject(h, JobObjectExtendedLimitInformation, &limits, sizeof limits);
		}
		return h;
	}();
	return job;
}

// One helper process: two pipes, a thread writing to it (so a helper that
// stops reading never blocks OBS), one reading from it.
class Helper {
public:
	using OnMessage = std::function<void(hp::Msg type, hp::Reader &payload)>;
	using OnExit = std::function<void(DWORD code)>;
	// Appended to a frame request: the audio since the last one.
	using AudioHook = std::function<void(hp::Writer &)>;

	~Helper() { stop(); }

	bool start(const std::vector<uint8_t> &config, OnMessage onMessage, OnExit onExit, AudioHook audio,
		   std::string &error)
	{
		onMessage_ = std::move(onMessage);
		onExit_ = std::move(onExit);
		audio_ = std::move(audio);

		SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
		HANDLE childIn = nullptr, childOut = nullptr;
		if (!CreatePipe(&childIn, &toHelper_, &sa, 1 << 20) ||
		    !CreatePipe(&fromHelper_, &childOut, &sa, 1 << 20)) {
			error = "can't make pipes (error " + std::to_string(GetLastError()) + ")";
			closeAll(childIn, childOut);
			return false;
		}
		SetHandleInformation(toHelper_, HANDLE_FLAG_INHERIT, 0);
		SetHandleInformation(fromHelper_, HANDLE_FLAG_INHERIT, 0);

		// Only the two pipe ends are inherited, none of OBS's handles.
		SIZE_T size = 0;
		InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
		std::vector<uint8_t> attributes(size);
		auto *list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributes.data());
		HANDLE inherit[2] = {childIn, childOut};
		STARTUPINFOEXW si = {};
		si.StartupInfo.cb = sizeof si;
		const std::wstring exe = helperPath();
		std::wstring cmd = L"\"" + exe + L"\" --in " + std::to_wstring((uintptr_t)childIn) + L" --out " +
				   std::to_wstring((uintptr_t)childOut);
		PROCESS_INFORMATION pi = {};
		const bool made = InitializeProcThreadAttributeList(list, 1, 0, &size) &&
				  UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit,
							    sizeof inherit, nullptr, nullptr);
		si.lpAttributeList = list;
		const bool started =
			made && CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, TRUE,
					       EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW | CREATE_SUSPENDED,
					       nullptr, nullptr, &si.StartupInfo, &pi);
		const DWORD startError = GetLastError();
		if (made) {
			DeleteProcThreadAttributeList(list);
		}
		CloseHandle(childIn);
		CloseHandle(childOut);
		if (!started) {
			error = "can't start " + std::string(hp::kExeName) + " (error " + std::to_string(startError) +
				")";
			closeAll(nullptr, nullptr);
			return false;
		}
		process_ = pi.hProcess;
		if (HANDLE job = helperJob()) {
			AssignProcessToJobObject(job, process_);
		}
		ResumeThread(pi.hThread);
		CloseHandle(pi.hThread);

		queue_.push_back(config);
		writer_ = std::thread([this] { writeLoop(); });
		reader_ = std::thread([this] { readLoop(); });
		return true;
	}

	void post(std::vector<uint8_t> message)
	{
		{
			std::lock_guard lock(mutex_);
			queue_.push_back(std::move(message));
		}
		wake_.notify_all();
	}

	void postFrame()
	{
		{
			std::lock_guard lock(mutex_);
			frameWanted_ = true;
		}
		wake_.notify_all();
	}

	// At once, with no exit report.
	void kill()
	{
		quiet_ = true;
		if (process_) {
			TerminateProcess(process_, 1);
		}
	}

	// Asks it to quit, waits up to `waitMs`, then kills it; no exit report.
	void stop(DWORD waitMs = 3000)
	{
		quiet_ = true;
		{
			std::lock_guard lock(mutex_);
			if (!closing_ && process_) {
				queue_.push_back(hp::Writer(hp::Msg::Quit).finish());
			}
			closing_ = true;
		}
		wake_.notify_all();
		if (process_ && WaitForSingleObject(process_, waitMs) != WAIT_OBJECT_0) {
			TerminateProcess(process_, 1);
			WaitForSingleObject(process_, 5000);
		}
		if (writer_.joinable()) {
			writer_.join();
		}
		if (reader_.joinable()) {
			reader_.join();
		}
		closeAll(nullptr, nullptr);
	}

private:
	void closeAll(HANDLE a, HANDLE b)
	{
		for (HANDLE *h : {&toHelper_, &fromHelper_, &process_}) {
			if (*h) {
				CloseHandle(*h);
				*h = nullptr;
			}
		}
		for (HANDLE h : {a, b}) {
			if (h) {
				CloseHandle(h);
			}
		}
	}

	bool write(const std::vector<uint8_t> &bytes)
	{
		size_t done = 0;
		while (done < bytes.size()) {
			DWORD wrote = 0;
			if (!WriteFile(toHelper_, bytes.data() + done, (DWORD)(bytes.size() - done), &wrote, nullptr)) {
				return false;
			}
			done += wrote;
		}
		return true;
	}

	void writeLoop()
	{
		for (;;) {
			std::deque<std::vector<uint8_t>> batch;
			bool frame = false, closing = false;
			{
				std::unique_lock lock(mutex_);
				wake_.wait(lock, [&] { return closing_ || frameWanted_ || !queue_.empty(); });
				batch.swap(queue_);
				frame = std::exchange(frameWanted_, false);
				closing = closing_;
			}
			for (const auto &message : batch) {
				if (!write(message)) {
					return;
				}
			}
			if (frame && !closing) {
				if (audio_) {
					hp::Writer audio(hp::Msg::Audio);
					audio_(audio);
					if (!write(audio.finish())) {
						return;
					}
				}
				if (!write(hp::Writer(hp::Msg::Frame).finish())) {
					return;
				}
			}
			if (closing) {
				return;
			}
		}
	}

	bool readExact(void *data, size_t size)
	{
		auto *p = static_cast<uint8_t *>(data);
		while (size) {
			DWORD got = 0;
			if (!ReadFile(fromHelper_, p, (DWORD)std::min<size_t>(size, 1u << 20), &got, nullptr) || !got) {
				return false;
			}
			p += got;
			size -= got;
		}
		return true;
	}

	void readLoop()
	{
		std::vector<uint8_t> payload;
		for (;;) {
			hp::Header header{};
			if (!readExact(&header, sizeof header) || header.size > hp::kMaxMessage) {
				break;
			}
			payload.resize(header.size);
			if (!readExact(payload.data(), payload.size())) {
				break;
			}
			hp::Reader r(payload.data(), payload.size());
			onMessage_((hp::Msg)header.type, r);
		}
		DWORD code = STILL_ACTIVE;
		if (WaitForSingleObject(process_, 5000) == WAIT_OBJECT_0) {
			GetExitCodeProcess(process_, &code);
		}
		if (!quiet_ && onExit_) {
			onExit_(code);
		}
	}

	OnMessage onMessage_;
	OnExit onExit_;
	AudioHook audio_;
	HANDLE process_ = nullptr;
	HANDLE toHelper_ = nullptr;
	HANDLE fromHelper_ = nullptr;
	std::thread writer_, reader_;
	std::mutex mutex_;
	std::condition_variable wake_;
	std::deque<std::vector<uint8_t>> queue_;
	bool frameWanted_ = false;
	bool closing_ = false;
	std::atomic<bool> quiet_{false};
};

void logFromHelper(hp::Reader &r)
{
	const int level = (int)r.u32();
	const std::string text = r.str();
	if (r.ok()) {
		blog(level, "%s", text.c_str());
	}
}

} // namespace

void setCrashDumpFolder(const std::string &folder)
{
	std::lock_guard lock(dumpMutex);
	dumpFolder = folder;
}

// --- ProjectMRenderer ------------------------------------------------------------

struct ProjectMRenderer::Impl {
	RendererConfig config;
	Events events;
	Helper helper;
	HANDLE mapping = nullptr;
	uint8_t *memory = nullptr;
	long reading = 2; // the frame slot this side owns (helper-protocol.hpp)

	mutable std::mutex mutex;
	hp::Status status;
	std::string error; // ours: the helper can't start, or stopped
	std::shared_ptr<AudioTap> tap;
	bool tapChanged = false;
	uint64_t audioCursor = 0;
	std::vector<float> audio;
	bool sawCrash = false;
	std::atomic<bool> silent{false}; // abandoned or released: no events

	void fail(const std::string &what)
	{
		blog(LOG_WARNING, "%s %s", kLog, what.c_str());
		std::lock_guard lock(mutex);
		error = what;
	}

	void onMessage(hp::Msg type, hp::Reader &r)
	{
		if (type == hp::Msg::Log) {
			logFromHelper(r);
		} else if (type == hp::Msg::Status) {
			hp::Status s;
			if (s.read(r)) {
				std::lock_guard lock(mutex);
				status = std::move(s);
			}
		} else if (type == hp::Msg::Event && !silent) {
			const auto kind = (hp::EventKind)r.u8();
			const std::string path = r.str();
			const std::string text = r.str();
			if (!r.ok()) {
				return;
			}
			switch (kind) {
			case hp::EventKind::Loading:
				if (events.presetLoading) {
					events.presetLoading(path);
				}
				break;
			case hp::EventKind::Failed:
				if (events.presetFailed) {
					events.presetFailed(path, text);
				}
				break;
			case hp::EventKind::Crashed: {
				std::lock_guard lock(mutex);
				sawCrash = true;
			}
				if (sessionDisconnecting()) {
					blog(LOG_WARNING, (std::string("%s ") + kNotBlamed).c_str(), kLog, path.c_str());
				} else if (events.presetCrashed) {
					events.presetCrashed(path, text);
				}
				break;
			case hp::EventKind::Refused:
				if (events.presetRefused) {
					events.presetRefused(path, text);
				}
				break;
			case hp::EventKind::Settled:
				if (events.presetSettled) {
					events.presetSettled(path);
				}
				break;
			}
		}
	}

	void onExit(DWORD code)
	{
		if (silent) {
			return;
		}
		std::string active;
		bool crashed;
		{
			std::lock_guard lock(mutex);
			active = status.active;
			crashed = sawCrash;
		}
		if (crashed && code == hp::kExitAfterCrash) {
			fail("the helper stopped after the crash; a new one takes over");
			return;
		}
		if (!expectedExit(code) && !active.empty()) {
			if (sessionDisconnecting()) {
				blog(LOG_WARNING, (std::string("%s ") + kNotBlamed).c_str(), kLog, active.c_str());
			} else if (events.presetCrashed) {
				events.presetCrashed(active,
						     "crashed the MilkDrop helper (exit code " + exitText(code) + ")");
			}
		}
		fail("the MilkDrop helper stopped (exit code " + exitText(code) + ")");
	}

	// On the helper's writer thread, before each frame request.
	void addAudio(hp::Writer &w)
	{
		std::shared_ptr<AudioTap> t;
		{
			std::lock_guard lock(mutex);
			t = tap;
			if (tapChanged) {
				tapChanged = false;
				audioCursor = t ? t->ring().written() : 0;
			}
		}
		if (!t) {
			return;
		}
		constexpr size_t kMaxFrames = 4800; // 100 ms at 48 kHz
		audio.resize(kMaxFrames * 2);
		const size_t frames = t->ring().readSince(audioCursor, audio.data(), kMaxFrames);
		w.raw(audio.data(), frames * 2 * sizeof(float));
	}
};

ProjectMRenderer::ProjectMRenderer(RendererConfig config, Events events) : impl_(std::make_unique<Impl>())
{
	Impl &m = *impl_;
	m.config = std::move(config);
	m.events = std::move(events);

	static std::atomic<uint32_t> counter{0};
	const std::string name = "Local\\pm-milkdrop-" + std::to_string(GetCurrentProcessId()) + "-" +
				 std::to_string(++counter);
	const size_t size = hp::frameMemorySize(m.config.width, m.config.height);
	m.mapping = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, (DWORD)(uint64_t(size) >> 32),
				       (DWORD)size, name.c_str());
	m.memory = m.mapping ? static_cast<uint8_t *>(MapViewOfFile(m.mapping, FILE_MAP_ALL_ACCESS, 0, 0, size))
			     : nullptr;
	if (!m.memory) {
		m.fail("no memory for frames (error " + std::to_string(GetLastError()) + ")");
		return;
	}
	auto *header = reinterpret_cast<hp::FrameHeader *>(m.memory);
	header->width = m.config.width;
	header->height = m.config.height;
	header->latest = 1; // the helper owns slot 0, this side slot 2

	hp::Config c;
	c.width = m.config.width;
	c.height = m.config.height;
	c.meshWidth = m.config.meshWidth;
	c.meshHeight = m.config.meshHeight;
	c.fps = m.config.fps;
	c.softCutSeconds = m.config.softCutSeconds;
	c.beatSensitivity = m.config.beatSensitivity;
	c.texturePaths = m.config.texturePaths;
	c.frameMemory = name;
	{
		std::lock_guard lock(dumpMutex);
		c.dumpFolder = dumpFolder;
	}
	std::string error;
	if (!m.helper.start(
		    c.write(), [&m](hp::Msg type, hp::Reader &r) { m.onMessage(type, r); },
		    [&m](DWORD code) { m.onExit(code); }, [&m](hp::Writer &w) { m.addAudio(w); }, error)) {
		m.fail(error);
	}
}

ProjectMRenderer::~ProjectMRenderer()
{
	impl_->helper.stop();
	if (impl_->memory) {
		UnmapViewOfFile(impl_->memory);
	}
	if (impl_->mapping) {
		CloseHandle(impl_->mapping);
	}
}

void ProjectMRenderer::setAudio(std::shared_ptr<AudioTap> tap)
{
	std::lock_guard lock(impl_->mutex);
	impl_->tap = std::move(tap);
	impl_->tapChanged = true;
}

void ProjectMRenderer::loadPreset(const std::string &path, bool smooth)
{
	impl_->helper.post(hp::Writer(hp::Msg::Load).u8(smooth).str(path).finish());
}

void ProjectMRenderer::setActive(bool active)
{
	impl_->helper.post(hp::Writer(hp::Msg::Active).u8(active).finish());
}

void ProjectMRenderer::requestFrame()
{
	impl_->helper.postFrame();
}

bool ProjectMRenderer::takeFrame(RendererFrame &frame)
{
	Impl &m = *impl_;
	if (!m.memory) {
		return false;
	}
	auto *header = reinterpret_cast<hp::FrameHeader *>(m.memory);
	if (header->latest & hp::kFresh) {
		m.reading = InterlockedExchange(&header->latest, m.reading) & 3;
	}
	const uint64_t serial = header->serial[m.reading];
	if (serial == 0 || serial == frame.serial) {
		return false;
	}
	const size_t bytes = hp::frameBytes(m.config.width, m.config.height);
	frame.pixels.resize(bytes);
	std::memcpy(frame.pixels.data(), m.memory + hp::kFrameHeaderSize + size_t(m.reading) * bytes, bytes);
	frame.width = m.config.width;
	frame.height = m.config.height;
	frame.serial = serial;
	return true;
}

uint64_t ProjectMRenderer::heartbeatNs() const
{
	std::lock_guard lock(impl_->mutex);
	return impl_->status.heartbeatNs;
}

uint64_t ProjectMRenderer::startedNs() const
{
	std::lock_guard lock(impl_->mutex);
	return impl_->status.startedNs;
}

uint64_t ProjectMRenderer::loadingSinceNs() const
{
	std::lock_guard lock(impl_->mutex);
	return impl_->status.loadingSinceNs;
}

std::string ProjectMRenderer::currentPreset() const
{
	std::lock_guard lock(impl_->mutex);
	return impl_->status.current;
}

std::string ProjectMRenderer::error() const
{
	std::lock_guard lock(impl_->mutex);
	return impl_->error.empty() ? impl_->status.error : impl_->error;
}

std::string ProjectMRenderer::activePreset() const
{
	std::lock_guard lock(impl_->mutex);
	return impl_->status.active;
}

void ProjectMRenderer::abandon()
{
	impl_->silent = true;
	impl_->helper.kill();
}

void ProjectMRenderer::release()
{
	impl_->silent = true;
	impl_->helper.kill();
}

// --- PreviewRenderer -------------------------------------------------------------

struct PreviewRenderer::Impl {
	std::vector<std::string> texturePaths;
	Events events;

	mutable std::mutex mutex;
	std::condition_variable wake;
	std::unique_ptr<Helper> helper;
	std::deque<Job> outstanding; // sent, not finished
	std::optional<Job> inFlight;
	bool restart = false;
	bool stopping = false;
	int fruitless = 0; // helpers in a row that ended without finishing a job
	std::thread supervisor;

	static bool same(const Job &a, const Job &b)
	{
		return a.presetPath == b.presetPath && a.thumbPath == b.thumbPath && a.stripPath == b.stripPath;
	}

	static std::vector<uint8_t> jobMessage(const Job &job)
	{
		return hp::Writer(hp::Msg::Job).str(job.presetPath).str(job.thumbPath).str(job.stripPath).finish();
	}

	static Job readJob(hp::Reader &r)
	{
		Job job;
		job.presetPath = r.str();
		job.thumbPath = r.str();
		job.stripPath = r.str();
		return job;
	}

	// Under `mutex`.
	void startHelper()
	{
		hp::Config c;
		c.texturePaths = texturePaths;
		{
			std::lock_guard lock(dumpMutex);
			c.dumpFolder = dumpFolder;
		}
		helper = std::make_unique<Helper>();
		std::string error;
		if (!helper->start(
			    c.write(), [this](hp::Msg type, hp::Reader &r) { onMessage(type, r); },
			    [this](DWORD code) { onExit(code); }, nullptr, error)) {
			blog(LOG_WARNING, "%s previews: %s", kLog, error.c_str());
			helper.reset();
			outstanding.clear();
			return;
		}
		for (const Job &job : outstanding) {
			helper->post(jobMessage(job));
		}
	}

	void onMessage(hp::Msg type, hp::Reader &r)
	{
		if (type == hp::Msg::Log) {
			logFromHelper(r);
		} else if (type == hp::Msg::Started) {
			Job job = readJob(r);
			{
				std::lock_guard lock(mutex);
				inFlight = job;
			}
			if (events.started) {
				events.started(job);
			}
		} else if (type == hp::Msg::Finished) {
			Job job = readJob(r);
			const bool ok = r.u8() != 0;
			bool atFault = r.u8() != 0;
			const std::string why = r.str();
			if (atFault && why.rfind("crashed", 0) == 0 && sessionDisconnecting()) {
				blog(LOG_WARNING, (std::string("%s previews: ") + kNotBlamed).c_str(), kLog,
				     job.presetPath.c_str());
				atFault = false;
			}
			finish(job, ok, atFault, why);
		} else if (type == hp::Msg::Idle && events.idle) {
			events.idle();
		}
	}

	void finish(const Job &job, bool ok, bool atFault, const std::string &why)
	{
		{
			std::lock_guard lock(mutex);
			inFlight.reset();
			fruitless = 0;
			for (auto it = outstanding.begin(); it != outstanding.end(); ++it) {
				if (same(*it, job)) {
					outstanding.erase(it);
					break;
				}
			}
		}
		if (events.finished) {
			events.finished(job, ok, atFault, why);
		}
	}

	void onExit(DWORD code)
	{
		std::optional<Job> job;
		{
			std::lock_guard lock(mutex);
			job.swap(inFlight);
		}
		if (job && !expectedExit(code)) {
			finish(*job, false, !sessionDisconnecting(),
			       "crashed the MilkDrop helper (exit code " + exitText(code) + ")");
		}
		std::lock_guard lock(mutex);
		if (!job && ++fruitless >= 3) {
			blog(LOG_WARNING, "%s previews: the helper keeps stopping (exit code %s); giving up for now", kLog,
			     exitText(code).c_str());
			outstanding.clear();
			fruitless = 0;
		}
		restart = true;
		wake.notify_all();
	}

	// Replaces helpers that stopped (not on their own reader thread, which
	// a replaced helper joins).
	void supervise()
	{
		std::unique_lock lock(mutex);
		for (;;) {
			wake.wait(lock, [&] { return stopping || restart; });
			if (stopping) {
				return;
			}
			restart = false;
			std::unique_ptr<Helper> old = std::move(helper);
			lock.unlock();
			old.reset(); // already ended: no wait
			lock.lock();
			if (!outstanding.empty() && !stopping) {
				startHelper();
			}
		}
	}
};

PreviewRenderer::PreviewRenderer(std::vector<std::string> texturePaths, Events events)
	: impl_(std::make_unique<Impl>())
{
	impl_->texturePaths = std::move(texturePaths);
	impl_->events = std::move(events);
	impl_->supervisor = std::thread([m = impl_.get()] { m->supervise(); });
}

PreviewRenderer::~PreviewRenderer()
{
	std::unique_ptr<Helper> helper;
	{
		std::lock_guard lock(impl_->mutex);
		impl_->stopping = true;
		helper = std::move(impl_->helper);
	}
	impl_->wake.notify_all();
	impl_->supervisor.join();
	helper.reset(); // waits up to 3 s, then kills it
}

void PreviewRenderer::enqueue(std::vector<Job> jobs)
{
	std::lock_guard lock(impl_->mutex);
	for (Job &job : jobs) {
		impl_->outstanding.push_back(job);
		if (impl_->helper) {
			impl_->helper->post(Impl::jobMessage(job));
		}
	}
	if (!impl_->helper && !impl_->outstanding.empty()) {
		impl_->startHelper();
	}
}

void PreviewRenderer::cancel()
{
	std::lock_guard lock(impl_->mutex);
	impl_->outstanding.clear();
	if (impl_->helper) {
		impl_->helper->post(hp::Writer(hp::Msg::Cancel).finish());
	}
}

size_t PreviewRenderer::pending() const
{
	std::lock_guard lock(impl_->mutex);
	return impl_->outstanding.size();
}

} // namespace pm::viz

#else // In OBS's process: the engine directly.

namespace pm::viz {

struct ProjectMRenderer::Impl {
	ProjectMEngine engine;
	Impl(RendererConfig config, Events events) : engine(std::move(config), std::move(events)) {}
};

ProjectMRenderer::ProjectMRenderer(RendererConfig config, Events events)
	: impl_(std::make_unique<Impl>(std::move(config), std::move(events)))
{
}
ProjectMRenderer::~ProjectMRenderer() = default;
void ProjectMRenderer::setAudio(std::shared_ptr<AudioTap> tap)
{
	// The ring lives in the tap: keep the tap alive with it.
	impl_->engine.setAudio(tap ? std::shared_ptr<const AudioRing>(tap, &tap->ring()) : nullptr);
}
void ProjectMRenderer::loadPreset(const std::string &path, bool smooth)
{
	impl_->engine.loadPreset(path, smooth);
}
void ProjectMRenderer::setActive(bool active)
{
	impl_->engine.setActive(active);
}
void ProjectMRenderer::requestFrame()
{
	impl_->engine.requestFrame();
}
bool ProjectMRenderer::takeFrame(RendererFrame &frame)
{
	return impl_->engine.takeFrame(frame);
}
uint64_t ProjectMRenderer::heartbeatNs() const
{
	return impl_->engine.heartbeatNs();
}
uint64_t ProjectMRenderer::startedNs() const
{
	return impl_->engine.startedNs();
}
uint64_t ProjectMRenderer::loadingSinceNs() const
{
	return impl_->engine.loadingSinceNs();
}
std::string ProjectMRenderer::currentPreset() const
{
	return impl_->engine.currentPreset();
}
std::string ProjectMRenderer::error() const
{
	return impl_->engine.error();
}
void ProjectMRenderer::abandon()
{
	impl_->engine.abandon();
}
void ProjectMRenderer::release()
{
	impl_->engine.release();
}
std::string ProjectMRenderer::activePreset() const
{
	return impl_->engine.activePreset();
}

struct PreviewRenderer::Impl {
	PreviewEngine engine;
	Impl(std::vector<std::string> paths, Events events) : engine(std::move(paths), std::move(events)) {}
};

PreviewRenderer::PreviewRenderer(std::vector<std::string> texturePaths, Events events)
	: impl_(std::make_unique<Impl>(std::move(texturePaths), std::move(events)))
{
}
PreviewRenderer::~PreviewRenderer() = default;
void PreviewRenderer::enqueue(std::vector<Job> jobs)
{
	impl_->engine.enqueue(std::move(jobs));
}
void PreviewRenderer::cancel()
{
	impl_->engine.cancel();
}
size_t PreviewRenderer::pending() const
{
	return impl_->engine.pending();
}

} // namespace pm::viz

#endif
