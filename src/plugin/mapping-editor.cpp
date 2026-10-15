#include "plugin/mapping-editor.hpp"
#include "plugin/mapping-controller.hpp"
#include "plugin/surface-editor.hpp"

#include <obs.h>

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace pm {

namespace {

QSpinBox *makeSpin()
{
	auto *spin = new QSpinBox;
	spin->setRange(-16384, 16384);
	spin->setKeyboardTracking(false);
	return spin;
}

void setRect(std::array<QSpinBox *, 4> &spins, const Quad &normalized, QSize size)
{
	auto b = quadBounds(normalized);
	const double scale[4] = {(double)size.width(), (double)size.height(), (double)size.width(),
				 (double)size.height()};
	for (int i = 0; i < 4; ++i) {
		QSignalBlocker block(spins[i]);
		spins[i]->setValue((int)std::lround(b[i] * scale[i]));
	}
}

// True when the spin boxes still show the quad's bounds (nothing typed).
bool spinsMatch(const std::array<QSpinBox *, 4> &spins, const Quad &normalized, QSize size)
{
	auto b = quadBounds(normalized);
	const double scale[4] = {(double)size.width(), (double)size.height(), (double)size.width(),
				 (double)size.height()};
	for (int i = 0; i < 4; ++i) {
		if (spins[i]->value() != (int)std::lround(b[i] * scale[i])) {
			return false;
		}
	}
	return true;
}

// Moves/scales the quad to the bounds in the spin boxes, keeping its shape.
Quad applySpins(const std::array<QSpinBox *, 4> &spins, const Quad &normalized, QSize size)
{
	double w = std::max(1, size.width());
	double h = std::max(1, size.height());
	return remapToBounds(normalized, spins[0]->value() / w, spins[1]->value() / h,
			     std::max(1, spins[2]->value()) / w, std::max(1, spins[3]->value()) / h);
}

QWidget *rectRow(std::array<QSpinBox *, 4> &spins)
{
	auto *row = new QWidget;
	auto *grid = new QGridLayout(row);
	grid->setContentsMargins(0, 0, 0, 0);
	const char *labels[4] = {"X", "Y", "W", "H"};
	for (int i = 0; i < 4; ++i) {
		spins[i] = makeSpin();
		grid->addWidget(new QLabel(labels[i]), 0, i * 2);
		grid->addWidget(spins[i], 0, i * 2 + 1);
	}
	return row;
}

} // namespace

MappingEditor::MappingEditor(MappingController *controller, QWidget *parent) : QWidget(parent), controller_(controller)
{
	buildUi();

	{
		QSignalBlocker b1(liveCheck_), b2(testPatternCheck_);
		liveCheck_->setChecked(controller_->live());
		testPatternCheck_->setChecked(controller_->testPattern());
	}

	connect(controller_, &MappingController::layoutChanged, this, &MappingEditor::refreshAll);
	connect(controller_, &MappingController::sliceEdited, this, &MappingEditor::refreshSliceEditor);
	connect(controller_, &MappingController::monitorsChanged, this, &MappingEditor::refreshAll);
	connect(controller_, &MappingController::liveChanged, this, [this](bool live) {
		QSignalBlocker block(liveCheck_);
		liveCheck_->setChecked(live);
	});
	connect(controller_, &MappingController::testPatternChanged, this, [this](bool on) {
		QSignalBlocker block(testPatternCheck_);
		testPatternCheck_->setChecked(on);
	});

	refreshAll();
}

void MappingEditor::buildUi()
{
	auto *outer = new QVBoxLayout(this);
	outer->setContentsMargins(4, 4, 4, 4);

	auto *toggles = new QHBoxLayout;
	liveCheck_ = new QCheckBox("Outputs live");
	liveCheck_->setToolTip("Open the fullscreen output windows on their displays");
	testPatternCheck_ = new QCheckBox("Test pattern");
	testPatternCheck_->setToolTip("Draw an alignment grid in every slice instead of content");
	auto *identify = new QPushButton("Identify");
	identify->setToolTip("Show each display's output name on that display");
	auto *undo = new QPushButton("Undo");
	auto *redo = new QPushButton("Redo");
	undo->setToolTip("Undo the last layout change (Ctrl+Z)");
	redo->setToolTip("Redo (Ctrl+Y)");
	toggles->addWidget(liveCheck_);
	toggles->addWidget(testPatternCheck_);
	toggles->addStretch();
	toggles->addWidget(undo);
	toggles->addWidget(redo);
	toggles->addWidget(identify);

	connect(undo, &QPushButton::clicked, controller_, &MappingController::undo);
	connect(redo, &QPushButton::clicked, controller_, &MappingController::redo);
	auto *undoShortcut = new QShortcut(QKeySequence::Undo, this);
	auto *redoShortcut = new QShortcut(QKeySequence::Redo, this);
	undoShortcut->setContext(Qt::WidgetWithChildrenShortcut);
	redoShortcut->setContext(Qt::WidgetWithChildrenShortcut);
	connect(undoShortcut, &QShortcut::activated, controller_, &MappingController::undo);
	connect(redoShortcut, &QShortcut::activated, controller_, &MappingController::redo);
	auto updateUndo = [this, undo, redo] {
		undo->setEnabled(controller_->canUndo());
		redo->setEnabled(controller_->canRedo());
	};
	connect(controller_, &MappingController::undoStateChanged, this, updateUndo);
	updateUndo();
	outer->addLayout(toggles);
	connect(liveCheck_, &QCheckBox::toggled, controller_, &MappingController::setLive);
	connect(testPatternCheck_, &QCheckBox::toggled, controller_, &MappingController::setTestPattern);
	connect(identify, &QPushButton::clicked, controller_, &MappingController::identify);

	// Arrangement editor
	auto *editorPanel = new QWidget;
	auto *editorLayout = new QVBoxLayout(editorPanel);
	editorLayout->setContentsMargins(0, 0, 0, 0);
	editor_ = new SurfaceEditor(controller_);
	editorLayout->addWidget(editor_, 1);

	auto *arrangeButtons = new QHBoxLayout;
	auto *setUp = new QPushButton("Set up displays");
	setUp->setToolTip("Add an output for every connected display except the one OBS is on");
	auto *arrange = new QPushButton("Auto-arrange");
	arrange->setToolTip("Reposition every slice on the canvas");
	auto *arrangeMenu = new QMenu(arrange);
	auto *matchDesktop = arrangeMenu->addAction("Match Windows display layout");
	auto *pack = arrangeMenu->addAction("Pack at native size");
	arrange->setMenu(arrangeMenu);
	arrangeButtons->addWidget(setUp);
	arrangeButtons->addWidget(arrange);
	arrangeButtons->addStretch();

	// Canvas (OBS base resolution)
	auto *canvasWidth = new QSpinBox;
	auto *canvasHeight = new QSpinBox;
	for (QSpinBox *spin : {canvasWidth, canvasHeight}) {
		spin->setRange(32, 16384);
		spin->setSingleStep(2);
		spin->setSuffix(" px");
	}
	auto *applyCanvas = new QPushButton("Apply");
	applyCanvas->setToolTip("Set the OBS base and output resolution");
	auto *fitCanvas = new QPushButton("Fit to boxes");
	fitCanvas->setToolTip("Resize the canvas to wrap the boxes with every display at native resolution,\n"
			      "keeping the arrangement and trimming empty space");
	arrangeButtons->addWidget(new QLabel("Canvas"));
	arrangeButtons->addWidget(canvasWidth);
	arrangeButtons->addWidget(new QLabel("x"));
	arrangeButtons->addWidget(canvasHeight);
	arrangeButtons->addWidget(applyCanvas);
	arrangeButtons->addWidget(fitCanvas);
	editorLayout->addLayout(arrangeButtons);

	auto showCanvas = [canvasWidth, canvasHeight](QSize size) {
		QSignalBlocker bw(canvasWidth), bh(canvasHeight);
		canvasWidth->setValue(size.width());
		canvasHeight->setValue(size.height());
	};
	showCanvas(controller_->canvasSize());
	connect(controller_, &MappingController::canvasChanged, this, showCanvas);

	// Spells out exactly what changes, including the streaming/recording
	// (output) resolution, which follows the canvas proportionally.
	auto confirmCanvas = [this](const QString &title, QSize base) {
		const QSize current = controller_->canvasSize();
		const QSize output = controller_->plannedOutputSize(base);
		QString text = QString("Canvas (base) resolution: %1x%2 to %3x%4.\n"
				       "Output (scaled) resolution for streaming and recording: %5x%6.\n\n"
				       "Sources in your scenes are not moved or resized; you may need to "
				       "reposition them afterwards.\n\nContinue?")
				       .arg(current.width())
				       .arg(current.height())
				       .arg(base.width())
				       .arg(base.height())
				       .arg(output.width())
				       .arg(output.height());
		return QMessageBox::question(this, title, text) == QMessageBox::Yes;
	};
	connect(applyCanvas, &QPushButton::clicked, this, [this, canvasWidth, canvasHeight, confirmCanvas, showCanvas] {
		QSize size(canvasWidth->value(), canvasHeight->value());
		if (size == controller_->canvasSize()) {
			return;
		}
		if (!confirmCanvas("Canvas size", size)) {
			showCanvas(controller_->canvasSize());
			return;
		}
		QString error;
		if (!controller_->setCanvasSize(size, &error)) {
			QMessageBox::warning(this, "Canvas size", error);
			showCanvas(controller_->canvasSize());
		}
	});
	connect(fitCanvas, &QPushButton::clicked, this, [this] {
		const QString text = "Resize the canvas to wrap the boxes at native resolution?\n\n"
				     "The output (scaled) resolution for streaming and recording changes in "
				     "proportion. Sources in your scenes are not moved or resized.";
		if (QMessageBox::question(this, "Fit canvas to boxes", text) != QMessageBox::Yes) {
			return;
		}
		QString error;
		if (!controller_->fitCanvasToSlices(&error)) {
			QMessageBox::warning(this, "Fit canvas to boxes", error);
		}
	});

	connect(setUp, &QPushButton::clicked, this, [this] {
		int added = controller_->setUpDisplays();
		if (added == 0) {
			QMessageBox::information(this, "Set up displays",
						 "Every connected display already has an output.\n"
						 "(The display OBS is on is left free for the OBS window.)");
		}
	});
	auto confirmArrange = [this](MappingController::ArrangeMode mode) {
		if (QMessageBox::question(this, "Auto-arrange",
					  "Rearrange every slice on the canvas? Current positions will be replaced.") ==
		    QMessageBox::Yes) {
			controller_->arrangeAll(mode);
		}
	};
	connect(matchDesktop, &QAction::triggered, this,
		[confirmArrange] { confirmArrange(MappingController::ArrangeMode::MatchDesktop); });
	connect(pack, &QAction::triggered, this, [confirmArrange] { confirmArrange(MappingController::ArrangeMode::Pack); });
	connect(editor_, &SurfaceEditor::selectionChanged, this, [this](const QString &outputId, int slice) {
		selectedOutputId_ = outputId.toStdString();
		selectedSlice_ = slice;
		refreshAll();
	});

	// Details beside the arrangement view; scrolls if the window is short.
	auto *details = new QWidget;
	auto *root = new QVBoxLayout(details);
	root->setContentsMargins(0, 0, 0, 0);
	auto *scroll = new QScrollArea;
	scroll->setWidgetResizable(true);
	scroll->setFrameShape(QFrame::NoFrame);
	scroll->setWidget(details);
	scroll->setMinimumWidth(340);

	auto *splitter = new QSplitter(Qt::Horizontal);
	splitter->addWidget(editorPanel);
	splitter->addWidget(scroll);
	splitter->setStretchFactor(0, 1);
	splitter->setStretchFactor(1, 0);
	splitter->setSizes({800, 380});
	splitter->setHandleWidth(8);
	splitter->setChildrenCollapsible(false);
	outer->addWidget(splitter);

	// Outputs
	outputList_ = new QListWidget;
	outputList_->setMinimumHeight(120);
	root->addWidget(new QLabel("Outputs"));
	root->addWidget(outputList_);

	auto *outputButtons = new QHBoxLayout;
	auto *addOutput = new QPushButton("Add output");
	auto *addPreview = new QPushButton("Add preview");
	removeOutputButton_ = new QPushButton("Remove");
	outputButtons->addWidget(addOutput);
	outputButtons->addWidget(addPreview);
	outputButtons->addWidget(removeOutputButton_);
	root->addLayout(outputButtons);

	connect(addOutput, &QPushButton::clicked, this, [this] {
		selectedOutputId_ = controller_->addOutput(OutputKind::Projection);
		selectedSlice_ = 0;
		refreshAll();
	});
	connect(addPreview, &QPushButton::clicked, this, [this] {
		selectedOutputId_ = controller_->addOutput(OutputKind::Preview);
		refreshAll();
	});
	connect(removeOutputButton_, &QPushButton::clicked, this, [this] {
		if (!selectedOutputId_.empty()) {
			std::string id = selectedOutputId_;
			selectedOutputId_.clear();
			controller_->removeOutput(id);
		}
	});
	connect(outputList_, &QListWidget::currentRowChanged, this, [this](int row) {
		const auto &outputs = controller_->layout().outputs;
		selectedOutputId_ = row >= 0 && row < (int)outputs.size() ? outputs[row].id : std::string();
		selectedSlice_ = 0;
		refreshOutputEditor();
	});

	// Selected output
	outputGroup_ = new QGroupBox("Output");
	auto *outputForm = new QFormLayout(outputGroup_);
	nameEdit_ = new QLineEdit;
	monitorCombo_ = new QComboBox;
	outputEnabledCheck_ = new QCheckBox("Enabled");
	outputForm->addRow("Name", nameEdit_);
	outputForm->addRow("Monitor", monitorCombo_);
	outputForm->addRow("", outputEnabledCheck_);
	root->addWidget(outputGroup_);

	connect(nameEdit_, &QLineEdit::editingFinished, this, &MappingEditor::commitOutputFields);
	connect(monitorCombo_, &QComboBox::currentIndexChanged, this, &MappingEditor::commitOutputFields);
	connect(outputEnabledCheck_, &QCheckBox::toggled, this, &MappingEditor::commitOutputFields);

	// Slices of the selected output
	sliceGroup_ = new QGroupBox("Slices");
	auto *sliceLayout = new QVBoxLayout(sliceGroup_);
	sliceList_ = new QListWidget;
	sliceList_->setMinimumHeight(90);
	sliceLayout->addWidget(sliceList_);

	auto *sliceButtons = new QHBoxLayout;
	auto *addSlice = new QPushButton("Add slice");
	removeSliceButton_ = new QPushButton("Remove slice");
	sliceButtons->addWidget(addSlice);
	sliceButtons->addWidget(removeSliceButton_);
	sliceLayout->addLayout(sliceButtons);

	sliceEnabledCheck_ = new QCheckBox("Slice enabled");
	sliceLayout->addWidget(sliceEnabledCheck_);
	inputLabel_ = new QLabel;
	sliceLayout->addWidget(inputLabel_);
	sliceLayout->addWidget(rectRow(inputSpins_));
	outputLabel_ = new QLabel;
	sliceLayout->addWidget(outputLabel_);
	sliceLayout->addWidget(rectRow(outputSpins_));
	root->addWidget(sliceGroup_);
	root->addStretch();

	connect(sliceList_, &QListWidget::currentRowChanged, this, [this](int row) {
		selectedSlice_ = std::max(0, row);
		refreshSliceEditor();
	});
	connect(addSlice, &QPushButton::clicked, this, [this] {
		const Output *o = selectedOutput();
		if (!o) {
			return;
		}
		Output copy = *o;
		Slice s;
		s.name = "Slice " + std::to_string(copy.slices.size() + 1);
		copy.slices.push_back(s);
		selectedSlice_ = (int)copy.slices.size() - 1;
		controller_->updateOutput(copy);
	});
	connect(removeSliceButton_, &QPushButton::clicked, this, [this] {
		const Output *o = selectedOutput();
		if (!o || selectedSlice_ >= (int)o->slices.size()) {
			return;
		}
		Output copy = *o;
		copy.slices.erase(copy.slices.begin() + selectedSlice_);
		selectedSlice_ = std::max(0, selectedSlice_ - 1);
		controller_->updateOutput(copy);
	});
	connect(sliceEnabledCheck_, &QCheckBox::toggled, this, &MappingEditor::commitSliceFields);
	for (QSpinBox *spin : inputSpins_) {
		connect(spin, &QSpinBox::valueChanged, this, &MappingEditor::commitSliceFields);
	}
	for (QSpinBox *spin : outputSpins_) {
		connect(spin, &QSpinBox::valueChanged, this, &MappingEditor::commitSliceFields);
	}
}

const Output *MappingEditor::selectedOutput() const
{
	return controller_->layout().find(selectedOutputId_);
}

const Slice *MappingEditor::selectedSlice(const Output &output) const
{
	if (selectedSlice_ < 0 || selectedSlice_ >= (int)output.slices.size()) {
		return nullptr;
	}
	return &output.slices[selectedSlice_];
}

QSize MappingEditor::outputPixelSize(const Output &output) const
{
	if (const MonitorInfo *m = findMonitor(controller_->monitors(), output.monitor)) {
		return m->pixelSize;
	}
	return QSize(1920, 1080);
}

void MappingEditor::refreshAll()
{
	if (!controller_->layout().find(selectedOutputId_) && !controller_->layout().outputs.empty()) {
		selectedOutputId_ = controller_->layout().outputs.front().id;
	}
	refreshOutputList();
	refreshOutputEditor();
}

void MappingEditor::refreshOutputList()
{
	QSignalBlocker block(outputList_);
	outputList_->clear();
	int row = 0, selectedRow = -1;
	for (const Output &o : controller_->layout().outputs) {
		QString text = QString::fromStdString(o.name);
		if (o.kind == OutputKind::Preview) {
			text += " [preview]";
		}
		const auto &outputs = controller_->layout().outputs;
		const bool shared = !o.monitor.devicePath.empty() &&
				    std::count_if(outputs.begin(), outputs.end(), [&o](const Output &x) {
					    return x.monitor.devicePath == o.monitor.devicePath;
				    }) > 1;
		if (!controller_->isConnected(o.monitor)) {
			text += " (monitor missing)";
		} else if (!o.enabled) {
			text += " (disabled)";
		} else if (shared) {
			text += " (shares a monitor)";
		}
		outputList_->addItem(text);
		if (o.id == selectedOutputId_) {
			selectedRow = row;
		}
		++row;
	}
	outputList_->setCurrentRow(selectedRow);
	removeOutputButton_->setEnabled(selectedRow >= 0);
}

void MappingEditor::refreshOutputEditor()
{
	const Output *o = selectedOutput();
	outputGroup_->setEnabled(o != nullptr);
	sliceGroup_->setVisible(o && o->kind == OutputKind::Projection);
	if (!o) {
		return;
	}

	{
		QSignalBlocker b1(nameEdit_), b2(monitorCombo_), b3(outputEnabledCheck_);
		nameEdit_->setText(QString::fromStdString(o->name));
		outputEnabledCheck_->setChecked(o->enabled);

		monitorCombo_->clear();
		int current = -1;
		for (const MonitorInfo &m : controller_->monitors()) {
			if (m.devicePath == o->monitor.devicePath) {
				current = monitorCombo_->count();
			}
			monitorCombo_->addItem(m.label(), QString::fromStdString(m.devicePath));
		}
		if (current < 0 && !o->monitor.devicePath.empty()) {
			current = monitorCombo_->count();
			monitorCombo_->addItem(QString::fromStdString(o->monitor.label) + " (disconnected)",
					       QString::fromStdString(o->monitor.devicePath));
		}
		monitorCombo_->setCurrentIndex(current);
	}

	{
		QSignalBlocker block(sliceList_);
		sliceList_->clear();
		for (const Slice &s : o->slices) {
			sliceList_->addItem(QString::fromStdString(s.name) + (s.enabled ? "" : " (disabled)"));
		}
		if (selectedSlice_ >= (int)o->slices.size()) {
			selectedSlice_ = (int)o->slices.size() - 1;
		}
		sliceList_->setCurrentRow(selectedSlice_);
	}
	refreshSliceEditor();
}

void MappingEditor::refreshSliceEditor()
{
	const Output *o = selectedOutput();
	const Slice *s = o ? selectedSlice(*o) : nullptr;
	editor_->setSelection(selectedOutputId_, s ? selectedSlice_ : -1);
	removeSliceButton_->setEnabled(s != nullptr);
	sliceEnabledCheck_->setEnabled(s != nullptr);
	for (QSpinBox *spin : inputSpins_) {
		spin->setEnabled(s != nullptr);
	}
	for (QSpinBox *spin : outputSpins_) {
		spin->setEnabled(s != nullptr);
	}
	if (!s) {
		return;
	}

	QSize canvas = controller_->canvasSize();
	QSize out = outputPixelSize(*o);
	inputLabel_->setText(QString("Source region on canvas (%1x%2 px)").arg(canvas.width()).arg(canvas.height()));
	outputLabel_->setText(QString("Placement on output (%1x%2 px)").arg(out.width()).arg(out.height()));

	QSignalBlocker block(sliceEnabledCheck_);
	sliceEnabledCheck_->setChecked(s->enabled);
	setRect(inputSpins_, s->input, canvas);
	setRect(outputSpins_, s->output, out);
}

void MappingEditor::commitOutputFields()
{
	const Output *o = selectedOutput();
	if (!o) {
		return;
	}
	Output copy = *o;
	copy.name = nameEdit_->text().toStdString();
	copy.enabled = outputEnabledCheck_->isChecked();

	std::string devicePath = monitorCombo_->currentData().toString().toStdString();
	if (devicePath != copy.monitor.devicePath) {
		copy.monitor.devicePath = devicePath;
		for (const MonitorInfo &m : controller_->monitors()) {
			if (m.devicePath == devicePath) {
				copy.monitor = m.ref();
			}
		}
		if (copy.kind == OutputKind::Projection && controller_->isConsoleMonitor(copy.monitor)) {
			const auto answer = QMessageBox::warning(
				this, "Monitor OBS is on",
				"This is the monitor OBS is on. A live projection output covers it completely "
				"(no border, always on top, no cursor).\n\n"
				"To get back, use the \"Projection Mapping: Turn outputs off\" hotkey (default "
				"Ctrl+Shift+F12; see Settings > Hotkeys). Outputs are "
				"not turned back on automatically at startup while this is set.\n\n"
				"Use this monitor anyway?",
				QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
			if (answer != QMessageBox::Yes) {
				refreshOutputEditor(); // put the combo back
				return;
			}
		}
	}
	if (copy.name == o->name && copy.enabled == o->enabled && copy.monitor.devicePath == o->monitor.devicePath) {
		return; // nothing changed (e.g. focus left the name field)
	}
	controller_->updateOutput(copy);
}

void MappingEditor::commitSliceFields()
{
	const Output *o = selectedOutput();
	if (!o || !selectedSlice(*o)) {
		return;
	}
	Output copy = *o;
	Slice &s = copy.slices[selectedSlice_];
	s.enabled = sliceEnabledCheck_->isChecked();
	// Only rewrite a quad whose numbers were edited, and keep its shape so
	// toggling "enabled" or nudging X never flattens a warp.
	const QSize canvas = controller_->canvasSize();
	const QSize out = outputPixelSize(copy);
	if (!spinsMatch(inputSpins_, s.input, canvas)) {
		s.input = applySpins(inputSpins_, s.input, canvas);
	}
	if (!spinsMatch(outputSpins_, s.output, out)) {
		s.output = applySpins(outputSpins_, s.output, out);
	}
	controller_->updateOutput(copy);
}

} // namespace pm
