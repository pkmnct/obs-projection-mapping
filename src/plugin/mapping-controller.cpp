#include "plugin/mapping-controller.hpp"
#include "plugin/identify-overlay.hpp"
#include "plugin/output-window.hpp"

#include <obs-frontend-api.h>
#include <obs.h>
#include <util/config-file.h>

#include <QGuiApplication>
#include <QMainWindow>
#include <QScreen>
#include <QTimer>

#include <algorithm>

namespace pm {

MappingController::MappingController(QObject *parent) : QObject(parent), saveTimer_(new QTimer(this))
{
	// Edits are persisted with the scene collection; debounce so dragging a
	// spin box does not trigger a save per step.
	saveTimer_->setSingleShot(true);
	saveTimer_->setInterval(1000);
	connect(saveTimer_, &QTimer::timeout, this, [] { obs_frontend_save(); });

	connect(qApp, &QGuiApplication::screenAdded, this, [this](QScreen *) {
		refreshMonitors();
		sync();
	});
	connect(qApp, &QGuiApplication::screenRemoved, this, &MappingController::onScreenRemoved);

	refreshMonitors();
}

MappingController::~MappingController()
{
	closeAll();
}

void MappingController::setLayout(Layout layout)
{
	layout_ = std::move(layout);
	sync();
	emit layoutChanged();
}

void MappingController::updateOutput(const Output &output)
{
	if (Output *existing = layout_.find(output.id)) {
		*existing = output;
		edited();
	}
}

std::string MappingController::addOutput(OutputKind kind)
{
	Output o;
	o.kind = kind;
	o.id = layout_.uniqueId(kind == OutputKind::Preview ? "preview" : "output");
	int number = 1 + (int)std::count_if(layout_.outputs.begin(), layout_.outputs.end(),
					     [kind](const Output &x) { return x.kind == kind; });
	o.name = (kind == OutputKind::Preview ? "Preview " : "Output ") + std::to_string(number);
	if (kind == OutputKind::Projection) {
		Slice s;
		s.name = "Slice 1";
		o.slices.push_back(s);
	}

	// Default to the first monitor no other output uses yet, preferring
	// anything other than the console monitor OBS is on.
	QScreen *console = consoleScreen();
	std::vector<const MonitorInfo *> candidates;
	for (const MonitorInfo &m : monitors_) {
		if (m.screen != console || kind == OutputKind::Preview) {
			candidates.push_back(&m);
		}
	}
	for (const MonitorInfo &m : monitors_) {
		if (m.screen == console && kind == OutputKind::Projection) {
			candidates.push_back(&m);
		}
	}
	for (const MonitorInfo *mp : candidates) {
		const MonitorInfo &m = *mp;
		bool used = std::any_of(layout_.outputs.begin(), layout_.outputs.end(),
					[&m](const Output &x) { return x.monitor.devicePath == m.devicePath; });
		if (!used) {
			o.monitor = m.ref();
			break;
		}
	}

	layout_.outputs.push_back(o);
	edited();
	return o.id;
}

void MappingController::removeOutput(const std::string &id)
{
	auto &outputs = layout_.outputs;
	outputs.erase(std::remove_if(outputs.begin(), outputs.end(), [&id](const Output &o) { return o.id == id; }),
		      outputs.end());
	edited();
}

QScreen *MappingController::consoleScreen() const
{
	auto *mainWindow = static_cast<QMainWindow *>(obs_frontend_get_main_window());
	return mainWindow ? mainWindow->screen() : nullptr;
}

int MappingController::setUpDisplays()
{
	QScreen *console = consoleScreen();
	int added = 0;
	for (const MonitorInfo &m : monitors_) {
		if (m.screen == console) {
			continue;
		}
		bool used = std::any_of(layout_.outputs.begin(), layout_.outputs.end(),
					[&m](const Output &o) { return o.monitor.devicePath == m.devicePath; });
		if (used) {
			continue;
		}

		Output o;
		o.id = layout_.uniqueId("output");
		o.name = m.friendlyName.isEmpty() ? "Display " + std::to_string(added + 1)
						  : m.friendlyName.toStdString();
		o.monitor = m.ref();
		Slice s;
		s.name = "Slice 1";
		o.slices.push_back(s);
		layout_.outputs.push_back(o);
		++added;
	}
	if (added) {
		arrangeAll();
	}
	return added;
}

void MappingController::arrangeAll(ArrangeMode mode)
{
	struct obs_video_info ovi;
	Size canvas{1920, 1080};
	if (obs_get_video_info(&ovi) && ovi.base_width && ovi.base_height) {
		canvas = {(double)ovi.base_width, (double)ovi.base_height};
	}

	std::vector<Slice *> slices;
	std::vector<Size> sizes;
	std::vector<Rect> desktop;
	bool allConnected = true;
	for (Output &o : layout_.outputs) {
		if (o.kind != OutputKind::Projection) {
			continue;
		}
		const MonitorInfo *m = findMonitor(monitors_, o.monitor);
		const double mw = m ? m->pixelSize.width() : 1920.0;
		const double mh = m ? m->pixelSize.height() : 1080.0;
		const double dpr = m ? m->screen->devicePixelRatio() : 1.0;
		const double mx = m ? m->geometry.x() * dpr : 0.0;
		const double my = m ? m->geometry.y() * dpr : 0.0;
		allConnected = allConnected && m;
		for (Slice &s : o.slices) {
			// A slice filling half the window needs half the monitor of canvas.
			auto b = quadBounds(s.output);
			slices.push_back(&s);
			sizes.push_back({std::max(1.0, b[2] * mw), std::max(1.0, b[3] * mh)});
			desktop.push_back({mx + b[0] * mw, my + b[1] * mh, std::max(1.0, b[2] * mw), std::max(1.0, b[3] * mh)});
		}
	}

	// Matching the desktop needs every monitor's position; fall back to
	// packing when any are disconnected.
	std::vector<Quad> rects = mode == ArrangeMode::MatchDesktop && allConnected ? arrangeLikeDesktop(desktop, canvas)
										    : arrangeOnCanvas(sizes, canvas);
	for (size_t i = 0; i < rects.size(); ++i) {
		slices[i]->input = rects[i];
	}
	edited();
}

QSize MappingController::canvasSize() const
{
	struct obs_video_info ovi;
	if (obs_get_video_info(&ovi) && ovi.base_width && ovi.base_height) {
		return QSize((int)ovi.base_width, (int)ovi.base_height);
	}
	return QSize(1920, 1080);
}

bool MappingController::setCanvasSize(QSize size, QString *error)
{
	if (obs_video_active()) {
		*error = "Stop streaming, recording, replay buffer and virtual camera before changing the canvas size.";
		return false;
	}
	// Even dimensions keep 4:2:0 output formats happy; 16384 is the D3D11
	// texture limit.
	const int width = std::clamp(size.width() & ~1, 32, 16384);
	const int height = std::clamp(size.height() & ~1, 32, 16384);

	config_t *config = obs_frontend_get_profile_config();
	if (!config) {
		*error = "No active OBS profile.";
		return false;
	}
	// The rig shows the canvas 1:1, so the output (scaled) resolution
	// follows the base resolution.
	config_set_uint(config, "Video", "BaseCX", width);
	config_set_uint(config, "Video", "BaseCY", height);
	config_set_uint(config, "Video", "OutputCX", width);
	config_set_uint(config, "Video", "OutputCY", height);
	config_save_safe(config, "tmp", nullptr);
	obs_frontend_reset_video();

	QSize applied = canvasSize();
	if (applied != QSize(width, height)) {
		*error = QString("OBS did not accept %1x%2 (canvas is %3x%4); check the OBS log.")
				 .arg(width)
				 .arg(height)
				 .arg(applied.width())
				 .arg(applied.height());
		return false;
	}
	blog(LOG_INFO, "[projection-mapping] canvas set to %dx%d", width, height);
	sync();
	emit canvasChanged(applied);
	emit layoutChanged();
	return true;
}

bool MappingController::fitCanvasToSlices(QString *error)
{
	std::vector<Slice *> slices;
	std::vector<Quad> inputs;
	std::vector<Size> native;
	for (Output &o : layout_.outputs) {
		if (o.kind != OutputKind::Projection) {
			continue;
		}
		const MonitorInfo *m = findMonitor(monitors_, o.monitor);
		const double mw = m ? m->pixelSize.width() : 1920.0;
		const double mh = m ? m->pixelSize.height() : 1080.0;
		for (Slice &s : o.slices) {
			auto b = quadBounds(s.output);
			slices.push_back(&s);
			inputs.push_back(s.input);
			native.push_back({std::max(1.0, b[2] * mw), std::max(1.0, b[3] * mh)});
		}
	}
	if (slices.empty()) {
		*error = "There are no slices to fit the canvas to.";
		return false;
	}

	QSize current = canvasSize();
	CanvasFit fit = pm::fitCanvasToSlices(inputs, native, {(double)current.width(), (double)current.height()});
	QSize target((int)fit.canvas.width, (int)fit.canvas.height);
	if (target != current && !setCanvasSize(target, error)) {
		return false;
	}
	for (size_t i = 0; i < slices.size(); ++i) {
		slices[i]->input = fit.inputs[i];
	}
	edited();
	return true;
}

void MappingController::identify()
{
	for (const MonitorInfo &m : monitors_) {
		QString title = "Not used";
		QColor color(200, 200, 200);
		for (const Output &o : layout_.outputs) {
			if (o.monitor.devicePath != m.devicePath) {
				continue;
			}
			title = QString::fromStdString(o.name);
			uint32_t c = o.kind == OutputKind::Preview ? 0xFFFFFF : outputColor(projectionIndex(layout_, o.id));
			color = QColor((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF);
			break;
		}
		IdentifyOverlay::show(m.screen, title, m.label(), color);
	}
}

void MappingController::setLive(bool live)
{
	if (live_ == live) {
		return;
	}
	live_ = live;
	sync();
	emit liveChanged(live);
}

void MappingController::setTestPattern(bool enabled)
{
	if (testPattern_ == enabled) {
		return;
	}
	testPattern_ = enabled;
	sync();
	emit testPatternChanged(enabled);
}

bool MappingController::isConnected(const MonitorRef &ref) const
{
	return findMonitor(monitors_, ref) != nullptr;
}

void MappingController::closeAll()
{
	for (auto &[id, window] : windows_) {
		delete window;
	}
	windows_.clear();
}

void MappingController::shutdown()
{
	saveTimer_->stop();
	closeAll();
	emit shuttingDown();
}

void MappingController::refreshMonitors()
{
	monitors_ = enumerateMonitors();
	emit monitorsChanged();
}

void MappingController::onScreenRemoved(QScreen *screen)
{
	// Tear down windows on the departing screen before Qt deletes it.
	for (auto it = windows_.begin(); it != windows_.end();) {
		if (it->second->targetScreen() == screen) {
			delete it->second;
			it = windows_.erase(it);
		} else {
			++it;
		}
	}
	monitors_.erase(std::remove_if(monitors_.begin(), monitors_.end(),
				       [screen](const MonitorInfo &m) { return m.screen == screen; }),
			monitors_.end());
	emit monitorsChanged();
	// Re-enumerate once Qt has finished reshuffling the remaining screens.
	QTimer::singleShot(0, this, [this] {
		refreshMonitors();
		sync();
	});
}

void MappingController::sync()
{
	std::map<std::string, OutputWindow *> keep;

	if (live_) {
		for (const Output &o : layout_.outputs) {
			const MonitorInfo *monitor = findMonitor(monitors_, o.monitor);
			if (!o.enabled) {
				continue;
			}
			if (!monitor) {
				blog(LOG_INFO, "[projection-mapping] %s: monitor not connected (%s)", o.name.c_str(),
				     o.monitor.devicePath.empty() ? "none assigned" : o.monitor.label.c_str());
				continue;
			}

			OutputWindow *window = nullptr;
			auto it = windows_.find(o.id);
			if (it != windows_.end() && it->second->targetScreen() == monitor->screen &&
			    it->second->kind() == o.kind) {
				window = it->second;
				windows_.erase(it);
			} else {
				blog(LOG_INFO, "[projection-mapping] opening %s on %s", o.name.c_str(),
				     qUtf8Printable(monitor->label()));
				window = new OutputWindow(monitor->screen, o.kind);
			}
			window->setRender(buildRender(layout_, o, testPattern_));
			keep[o.id] = window;
		}
	}

	closeAll(); // anything not kept
	windows_ = std::move(keep);
}

void MappingController::edited()
{
	sync();
	emit layoutChanged();
	saveTimer_->start();
}

} // namespace pm
