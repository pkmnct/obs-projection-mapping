#pragma once

#include <QWidget>

#include <vector>

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QSpinBox;
class QTimer;
class QVBoxLayout;

namespace pm::tempo {

class BeatIndicator;

// The Tempo dock: the clock at a glance (BPM, which input drives it, the
// beat in the bar) and the controls a show needs: tap, resync, nudge, the
// internal tempo, which input to follow, and each input's status. Input
// settings are in a dialog behind "Settings...".
class TempoDock : public QWidget {
	Q_OBJECT

public:
	explicit TempoDock(QWidget *parent = nullptr);

private:
	void refresh();
	void rebuildInputRows();
	void openSettings();

	QLabel *bpm_;
	QLabel *source_;
	BeatIndicator *beats_;
	QComboBox *mode_;
	QDoubleSpinBox *internalBpm_;
	QSpinBox *quantum_;
	QComboBox *launch_;
	QVBoxLayout *inputRows_;
	QTimer *timer_;
	struct InputRow {
		int source;
		QLabel *light;
		QLabel *text;
	};
	std::vector<InputRow> rows_;
};

// The input settings dialog: one section per input.
void showTempoSettings(QWidget *parent);

} // namespace pm::tempo
