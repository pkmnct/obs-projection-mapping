#pragma once

// UI for the shared audio feed (audio-feed.hpp):
//   fillSourceCombo  the one source picker: master mix, OBS sources, then
//                    "Line in / audio device" and the input devices.
//   InputPanel       an input's level meter, gain, visual offset, channel
//                    pair and stereo/mono, live while it is shown.
//   openInputDialog  the panel in a small dialog, for places that only have
//                    OBS properties (a filter's Properties button).

#include "core/audio-input.hpp"

#include <QDialog>
#include <QWidget>

#include <memory>
#include <string>

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QSlider;
class QTimer;

namespace pm::audio {

class Feed;

// Fills `combo` (item data: the feed key) and selects `current`, kept as
// "(missing source)" if it is not there. With `withOff` the first item is
// "None (off)" (key "") and the master mix is "mix:1"; otherwise the
// master mix is "" .
void fillSourceCombo(QComboBox *combo, const std::string &current, bool withOff);

class LevelMeter : public QWidget {
public:
	explicit LevelMeter(QWidget *parent = nullptr);
	void push(const BlockLevels &levels, double dtSeconds);
	QSize sizeHint() const override;

protected:
	void paintEvent(QPaintEvent *event) override;

private:
	MeterBallistics left_, right_;
};

class InputPanel : public QWidget {
public:
	explicit InputPanel(QWidget *parent = nullptr);
	~InputPanel() override;
	// Shows the input `key` (a feed key: "" is the master mix) and keeps
	// it running while shown, so the meter moves.
	void setKey(const std::string &key);
	// Lets go of the input.
	void clear();

private:
	void load();
	void store();
	void flushSave();
	void tick();
	void release();

	std::shared_ptr<Feed> feed_;
	uint64_t meterId_ = 0;
	LevelMeter *meter_ = nullptr;
	QLabel *status_ = nullptr;
	QSlider *gain_ = nullptr;
	QLabel *gainLabel_ = nullptr;
	QDoubleSpinBox *offset_ = nullptr;
	QComboBox *pair_ = nullptr;
	QLabel *pairNote_ = nullptr;
	QComboBox *mode_ = nullptr;
	QTimer *timer_ = nullptr;
	QTimer *saveTimer_ = nullptr; // saves a moment after the last change
	bool loading_ = false;
};

// A dialog with the panel for `key`; returns when it is closed.
void openInputDialog(QWidget *parent, const std::string &key);

} // namespace pm::audio
