#pragma once

#include "core/layout.hpp"

#include <QWidget>

#include <array>
#include <string>

class QCheckBox;
class QComboBox;
class QGroupBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSpinBox;

namespace pm {

class MappingController;
class SurfaceEditor;

// Full editor: the arrangement view beside a details panel for outputs,
// their monitors and exact slice rectangles in pixels. Non-rectangular
// quads are edited by their bounding box for now.
class MappingEditor : public QWidget {
	Q_OBJECT

public:
	MappingEditor(MappingController *controller, QWidget *parent = nullptr);

private:
	void buildUi();
	void refreshAll();
	void refreshOutputList();
	void refreshOutputEditor();
	void refreshSliceEditor();

	const Output *selectedOutput() const;
	const Slice *selectedSlice(const Output &output) const;
	QSize outputPixelSize(const Output &output) const;

	void commitOutputFields();
	void commitSliceFields();

	MappingController *controller_;
	std::string selectedOutputId_;
	int selectedSlice_ = 0;

	SurfaceEditor *editor_;
	QCheckBox *liveCheck_;
	QCheckBox *testPatternCheck_;
	QListWidget *outputList_;
	QPushButton *removeOutputButton_;

	QGroupBox *outputGroup_;
	QLineEdit *nameEdit_;
	QComboBox *monitorCombo_;
	QCheckBox *outputEnabledCheck_;

	QGroupBox *sliceGroup_;
	QListWidget *sliceList_;
	QPushButton *removeSliceButton_;
	QCheckBox *sliceEnabledCheck_;
	std::array<QSpinBox *, 4> inputSpins_;
	std::array<QSpinBox *, 4> outputSpins_;
	QLabel *inputLabel_;
	QLabel *outputLabel_;
};

} // namespace pm
