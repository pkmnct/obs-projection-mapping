#pragma once

#include "core/layout.hpp"
#include "plugin/monitors.hpp"

#include <QObject>
#include <QSize>
#include <QString>

#include <map>
#include <string>
#include <vector>

class QScreen;
class QTimer;

namespace pm {

class OutputWindow;

// Owns the layout and keeps one OutputWindow per live, enabled output whose
// monitor is connected. All methods are UI-thread only.
class MappingController : public QObject {
	Q_OBJECT

public:
	explicit MappingController(QObject *parent = nullptr);
	~MappingController() override;

	const Layout &layout() const { return layout_; }
	void setLayout(Layout layout);

	// Replaces the output with the same id.
	void updateOutput(const Output &output);
	std::string addOutput(OutputKind kind);
	void removeOutput(const std::string &id);

	// One-click setup: adds a projection output for every connected monitor
	// not already used, skipping the console monitor OBS itself is on, then
	// auto-arranges. Returns the number of outputs added.
	int setUpDisplays();

	// The monitor the OBS main window is on.
	QScreen *consoleScreen() const;

	enum class ArrangeMode {
		MatchDesktop, // mirror the Windows display arrangement
		Pack,         // native size, left to right in rows
	};

	// Repositions every projection slice on the canvas.
	void arrangeAll(ArrangeMode mode = ArrangeMode::MatchDesktop);

	// OBS base canvas size in pixels.
	QSize canvasSize() const;

	// Sets the OBS base and output resolution (as in Settings > Video).
	// Fails while streaming, recording or the virtual camera is active.
	bool setCanvasSize(QSize size, QString *error);

	// Resizes the canvas to wrap every projection slice at its display's
	// native resolution, keeping the current arrangement.
	bool fitCanvasToSlices(QString *error);

	// Shows each monitor's output name on that monitor for a few seconds.
	void identify();

	bool live() const { return live_; }
	void setLive(bool live);

	bool testPattern() const { return testPattern_; }
	void setTestPattern(bool enabled);

	const std::vector<MonitorInfo> &monitors() const { return monitors_; }
	bool isConnected(const MonitorRef &ref) const;

	// Destroys every output window (OBS exit, scene collection change).
	void closeAll();

	// Called on OBS exit while graphics is still alive.
	void shutdown();

signals:
	void layoutChanged();
	void liveChanged(bool live);
	void testPatternChanged(bool enabled);
	void monitorsChanged();
	void canvasChanged(QSize size);
	// Release anything holding GPU resources; graphics is about to go away.
	void shuttingDown();

private:
	void refreshMonitors();
	void onScreenRemoved(QScreen *screen);
	void sync();
	void edited(); // layout changed by the user

	Layout layout_;
	bool live_ = false;
	bool testPattern_ = false;
	std::vector<MonitorInfo> monitors_;
	std::map<std::string, OutputWindow *> windows_;
	QTimer *saveTimer_;
};

} // namespace pm
