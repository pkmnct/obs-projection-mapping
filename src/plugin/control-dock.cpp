#include "plugin/control-dock.hpp"
#include "plugin/mapping-controller.hpp"
#include "plugin/mapping-editor.hpp"

#include <QCheckBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QScreen>
#include <QSignalBlocker>
#include <QVBoxLayout>

namespace pm {

namespace {
QPointer<QWidget> editorWindowInstance;
}

QWidget *editorWindow(MappingController *controller, QWidget *mainWindow)
{
	if (!editorWindowInstance) {
		auto *window = new QWidget(mainWindow, Qt::Window);
		window->setWindowTitle("Projection Mapping");
		auto *layout = new QVBoxLayout(window);
		layout->setContentsMargins(0, 0, 0, 0);
		layout->addWidget(new MappingEditor(controller));

		// Open at a comfortable size on the OBS monitor.
		QScreen *screen = mainWindow ? mainWindow->screen() : QGuiApplication::primaryScreen();
		QRect avail = screen->availableGeometry();
		QSize size(std::min(1280, avail.width() * 9 / 10), std::min(780, avail.height() * 9 / 10));
		window->resize(size);
		window->move(avail.center() - QPoint(size.width() / 2, size.height() / 2));
		editorWindowInstance = window;
	}
	return editorWindowInstance;
}

void showEditorWindow(MappingController *controller, QWidget *mainWindow)
{
	QWidget *window = editorWindow(controller, mainWindow);
	window->show();
	window->raise();
	window->activateWindow();
}

ControlDock::ControlDock(MappingController *controller, QWidget *openEditorTarget, QWidget *parent)
	: QWidget(parent),
	  controller_(controller)
{
	auto *root = new QVBoxLayout(this);

	auto *toggles = new QHBoxLayout;
	liveCheck_ = new QCheckBox("Outputs live");
	testPatternCheck_ = new QCheckBox("Test pattern");
	toggles->addWidget(liveCheck_);
	toggles->addWidget(testPatternCheck_);
	toggles->addStretch();
	root->addLayout(toggles);

	auto *buttons = new QHBoxLayout;
	auto *open = new QPushButton("Open editor");
	auto *identify = new QPushButton("Identify");
	buttons->addWidget(open);
	buttons->addWidget(identify);
	buttons->addStretch();
	root->addLayout(buttons);

	status_ = new QLabel;
	status_->setWordWrap(true);
	root->addWidget(status_);
	root->addStretch();

	status_->setToolTip("The \"Projection Mapping: Turn outputs off\" hotkey (default Ctrl+Shift+F12, "
			    "configurable in Settings > Hotkeys) turns outputs off");
	connect(liveCheck_, &QCheckBox::toggled, controller_, &MappingController::setLive);
	connect(testPatternCheck_, &QCheckBox::toggled, controller_, &MappingController::setTestPattern);
	connect(identify, &QPushButton::clicked, controller_, &MappingController::identify);
	connect(open, &QPushButton::clicked, this,
		[this, openEditorTarget] { showEditorWindow(controller_, openEditorTarget); });

	connect(controller_, &MappingController::liveChanged, this, [this](bool live) {
		QSignalBlocker block(liveCheck_);
		liveCheck_->setChecked(live);
	});
	connect(controller_, &MappingController::testPatternChanged, this, [this](bool on) {
		QSignalBlocker block(testPatternCheck_);
		testPatternCheck_->setChecked(on);
	});
	liveCheck_->setChecked(controller_->live());
	testPatternCheck_->setChecked(controller_->testPattern());
	connect(controller_, &MappingController::layoutChanged, this, &ControlDock::refreshStatus);
	connect(controller_, &MappingController::monitorsChanged, this, &ControlDock::refreshStatus);
	refreshStatus();
}

void ControlDock::refreshStatus()
{
	int total = 0, connected = 0;
	for (const Output &o : controller_->layout().outputs) {
		++total;
		if (controller_->isConnected(o.monitor)) {
			++connected;
		}
	}
	if (total == 0) {
		status_->setText("No outputs yet. Open the editor and click \"Set up displays\".");
	} else {
		status_->setText(QString("%1 output(s), %2 connected").arg(total).arg(connected));
	}
}

} // namespace pm
