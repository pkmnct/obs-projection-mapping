#pragma once

#include "core/layout.hpp"

#include <obs.h>

#include <QWidget>

#include <mutex>

class QScreen;

namespace pm {

// A borderless fullscreen window on one monitor that renders an output via
// its own obs_display. Modeled on OBS's OBSQTDisplay.
class OutputWindow : public QWidget {
	Q_OBJECT

public:
	OutputWindow(QScreen *screen, OutputKind kind);
	~OutputWindow() override;

	QScreen *targetScreen() const { return screen_; }
	OutputKind kind() const { return kind_; }

	// Thread-safe; the next frame uses the new snapshot.
	void setRender(OutputRender render);

	QPaintEngine *paintEngine() const override { return nullptr; }

protected:
	bool eventFilter(QObject *watched, QEvent *event) override;
	void paintEvent(QPaintEvent *event) override;
	void resizeEvent(QResizeEvent *event) override;
	void showEvent(QShowEvent *event) override;
	void closeEvent(QCloseEvent *event) override;

private:
	static void drawCallback(void *param, uint32_t cx, uint32_t cy);
	void createDisplay();
	void destroyDisplay();
	void placeOnScreen();
#ifdef __APPLE__
	void pinNative(); // idempotent; see output-window-macos.mm
#endif
	QSize pixelSize() const;

	QScreen *screen_;
	OutputKind kind_;
	obs_display_t *display_ = nullptr;
#ifdef __APPLE__
	bool pinned_ = false; // level and frame applied to the current native window
	bool repin_ = false;  // the native window was recreated since it was pinned
#endif

	std::mutex renderMutex_;
	OutputRender render_;
};

} // namespace pm
