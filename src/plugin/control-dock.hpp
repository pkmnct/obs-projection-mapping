#pragma once

#include <QWidget>

class QCheckBox;
class QLabel;

namespace pm {

class MappingController;

// Compact dock for running a show: go live, test pattern, identify, and a
// button that opens the full editor window.
class ControlDock : public QWidget {
	Q_OBJECT

public:
	ControlDock(MappingController *controller, QWidget *openEditorTarget, QWidget *parent = nullptr);

private:
	void refreshStatus();

	MappingController *controller_;
	QCheckBox *liveCheck_;
	QCheckBox *testPatternCheck_;
	QLabel *status_;
};

// Top-level editor window, created on first use and reused afterwards.
QWidget *editorWindow(MappingController *controller, QWidget *mainWindow);
void showEditorWindow(MappingController *controller, QWidget *mainWindow);

} // namespace pm
