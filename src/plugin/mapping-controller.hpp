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

	// Replaces the whole layout (scene collection load). Clears undo.
	void setLayout(Layout layout);

	// --- Undoable edits ---------------------------------------------------

	// Replaces the output with the same id.
	void updateOutput(const Output &output);
	std::string addOutput(OutputKind kind);
	void removeOutput(const std::string &id);

	// One-click setup: adds a projection output for every connected monitor
	// not already used, skipping the console monitor OBS itself is on, then
	// auto-arranges. Returns the number of outputs added.
	int setUpDisplays();

	enum class ArrangeMode {
		MatchDesktop, // mirror the Windows display arrangement
		Pack,         // native size, left to right in rows
	};

	// Repositions every projection slice on the canvas.
	void arrangeAll(ArrangeMode mode = ArrangeMode::MatchDesktop);

	// Resizes the canvas to wrap every projection slice at its display's
	// native resolution, keeping the current arrangement. The slice
	// positions are undoable; the canvas size itself is not.
	bool fitCanvasToSlices(QString *error);

	// Interactive edits (dragging in the arrangement view): preview updates
	// the outputs live without notifying layout listeners, and the first
	// real change records one undo step; end commits and schedules a save.
	// An edit that changed nothing (a click that only selects) leaves
	// history, the panels and the saved file alone. Undo and redo are
	// ignored while an edit is in progress.
	void beginSliceEdit();
	void previewSliceInput(const std::string &outputId, int slice, const Quad &input);
	void endSliceEdit();

	bool canUndo() const { return !undo_.empty(); }
	bool canRedo() const { return !redo_.empty(); }
	void undo();
	void redo();

	// --- Canvas -----------------------------------------------------------

	// OBS base canvas size in pixels.
	QSize canvasSize() const;

	// Output (scaled) resolution that setCanvasSize would apply with the
	// given base size: follows the base if it currently matches it,
	// otherwise keeps the current downscale ratio.
	QSize plannedOutputSize(QSize base) const;

	// Sets the OBS base resolution (as in Settings > Video) and the output
	// resolution from plannedOutputSize. Fails while any output is active;
	// on failure the previous settings are restored.
	bool setCanvasSize(QSize size, QString *error);

	// --- Monitors and live state -------------------------------------------

	// The monitor the OBS main window is on.
	QScreen *consoleScreen() const;
	bool isConsoleMonitor(const MonitorRef &ref) const;

	// True when going live would cover the OBS main window with a
	// projection output.
	bool coversConsole() const;

	// Shows each monitor's output name on that monitor for a few seconds.
	void identify();

	bool live() const { return live_; }
	void setLive(bool live);

	// Restores the saved live state at startup, unless the monitors
	// changed since it was saved (`monitors` is the fingerprint saved with
	// it), or doing so would cover the OBS window (outputs are frameless,
	// topmost and hide the cursor, so that would lock the user out).
	void restoreLive(bool live, const QString &monitors);

	// The connected monitors (connector and desktop position), to tell at
	// startup whether the displays are the ones the outputs were live on.
	QString monitorFingerprint() const;

	bool testPattern() const { return testPattern_; }
	void setTestPattern(bool enabled);

	const std::vector<MonitorInfo> &monitors() const { return monitors_; }
	bool isConnected(const MonitorRef &ref) const;

	// Scene collection is being unloaded: drop pending saves, close
	// windows, clear the layout and history.
	void resetForCollectionChange();

	// Called on OBS exit while graphics is still alive.
	void shutdown();

signals:
	void layoutChanged();
	void sliceEdited(); // during interactive edits, instead of layoutChanged
	void undoStateChanged();
	void liveChanged(bool live);
	void testPatternChanged(bool enabled);
	void monitorsChanged();
	void canvasChanged(QSize size);
	// Release anything holding GPU resources; graphics is about to go away.
	void shuttingDown();

private:
	void refreshMonitors();
	void watchScreen(QScreen *screen);
	void onScreenChanged(QScreen *screen);
	void onScreenRemoved(QScreen *screen);
	void closeWindowsOn(QScreen *screen);
	void closeAll();
	void sync();          // create/destroy windows and push render data
	void updateRenders(); // push render data to existing windows only
	void warnIfHdr();
	void pushUndo();
	void arrangeSlices(ArrangeMode mode); // no undo, no notification
	void edited(); // layout changed by the user

	Layout layout_;
	std::vector<Layout> undo_;
	std::vector<Layout> redo_;
	bool inSliceEdit_ = false;
	bool sliceEditChanged_ = false; // an undo step was recorded for this edit

	bool live_ = false;
	bool testPattern_ = false;
	bool hdrWarned_ = false;
	std::vector<MonitorInfo> monitors_;
	std::map<std::string, OutputWindow *> windows_;
	QTimer *saveTimer_;
};

} // namespace pm
