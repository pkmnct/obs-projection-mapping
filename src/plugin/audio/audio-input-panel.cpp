#include "plugin/audio/audio-input-panel.hpp"

#include "plugin/audio/audio-feed.hpp"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QSlider>
#include <QStandardItemModel>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace pm::audio {

namespace {

constexpr int kMeterHz = 30;
// The gain slider counts half dBs.
constexpr int kGainSteps = 2;

QString gainText(double db)
{
	return QString("%1%2 dB").arg(db > 0.0 ? "+" : "").arg(db, 0, 'f', 1);
}

} // namespace

void fillSourceCombo(QComboBox *combo, const std::string &current, bool withOff)
{
	combo->clear();
	if (withOff) {
		combo->addItem("None (off)", QString());
	}
	const QString wanted = QString::fromStdString(current);
	for (const Feed::Choice &choice : Feed::allChoices()) {
		QString key = QString::fromStdString(choice.key);
		if (withOff && !choice.header && key.isEmpty()) {
			key = QString::fromStdString(mixKey(1));
		}
		combo->addItem(QString::fromStdString(choice.label), choice.header ? QVariant() : QVariant(key));
		if (choice.header) {
			if (auto *model = qobject_cast<QStandardItemModel *>(combo->model())) {
				QStandardItem *item = model->item(combo->count() - 1);
				item->setFlags(item->flags() & ~(Qt::ItemIsSelectable | Qt::ItemIsEnabled));
			}
		}
	}
	int index = -1;
	for (int i = 0; i < combo->count(); ++i) {
		if (combo->itemData(i).isValid() && combo->itemData(i).toString() == wanted) {
			index = i;
			break;
		}
	}
	if (index < 0 && !wanted.isEmpty()) {
		// Kept until another is chosen: it may come back (another scene
		// collection, undo, the device plugged in again).
		const bool lineIn = parseFeedKey(current).kind == KeyKind::LineIn;
		combo->addItem(lineIn ? "(audio device not connected)" : "(missing source)", wanted);
		index = combo->count() - 1;
	}
	combo->setCurrentIndex(std::max(index, 0));
}

// --- LevelMeter -------------------------------------------------------------------

LevelMeter::LevelMeter(QWidget *parent) : QWidget(parent)
{
	setMinimumHeight(18);
	setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

QSize LevelMeter::sizeHint() const
{
	return {240, 18};
}

void LevelMeter::push(const BlockLevels &levels, double dtSeconds)
{
	left_.update(levels.peakLeft, levels.rmsLeft, dtSeconds);
	right_.update(levels.peakRight, levels.rmsRight, dtSeconds);
	update();
}

void LevelMeter::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	const QRect area = rect().adjusted(0, 0, -1, -1);
	const int clipWidth = 10;
	const QRect bars = area.adjusted(0, 0, -clipWidth - 3, 0);
	p.fillRect(area, palette().color(QPalette::Base));
	const double floorDb = MeterBallistics::kFloorDb;
	auto x = [&](double db) {
		const double t = std::clamp((db - floorDb) / -floorDb, 0.0, 1.0);
		return bars.left() + (int)std::lround(t * bars.width());
	};
	const QColor green(76, 175, 80), yellow(255, 193, 7), red(229, 57, 53);
	const int h = (bars.height() - 1) / 2;
	const MeterBallistics *sides[2] = {&left_, &right_};
	for (int s = 0; s < 2; ++s) {
		const MeterBallistics &m = *sides[s];
		const int top = bars.top() + s * (h + 1);
		// Green to -18 dBFS, yellow to -6, red above: aim the peaks
		// into the yellow.
		const int peak = x(m.peakDb());
		const int y18 = x(-18.0), y6 = x(-6.0);
		auto bar = [&](int from, int to, const QColor &color) {
			if (to > from) {
				QColor c = color;
				c.setAlpha(150);
				p.fillRect(QRect(from, top, to - from, h), c);
			}
		};
		bar(bars.left(), std::min(peak, y18), green);
		bar(y18, std::min(peak, y6), yellow);
		bar(y6, peak, red);
		const int rms = x(m.rmsDb());
		p.fillRect(QRect(bars.left(), top + h / 3, std::max(0, rms - bars.left()), std::max(1, h / 3)),
			   palette().color(QPalette::Text));
		const int hold = x(m.holdDb());
		p.fillRect(QRect(std::min(hold, bars.right() - 1), top, 2, h), m.holdDb() > -6.0 ? red : green);
	}
	const bool clipped = left_.clipped() || right_.clipped();
	const QRect clip(area.right() - clipWidth, area.top(), clipWidth, area.height());
	p.fillRect(clip, clipped ? red : palette().color(QPalette::Mid));
	p.setPen(palette().color(QPalette::Mid));
	p.drawRect(bars);
}

// --- InputPanel -------------------------------------------------------------------

InputPanel::InputPanel(QWidget *parent) : QWidget(parent)
{
	auto *form = new QFormLayout(this);
	form->setContentsMargins(0, 0, 0, 0);

	meter_ = new LevelMeter;
	status_ = new QLabel;
	status_->setWordWrap(true);
	auto *meterBox = new QVBoxLayout;
	meterBox->setSpacing(2);
	meterBox->addWidget(meter_);
	meterBox->addWidget(status_);
	form->addRow("Level", meterBox);

	gain_ = new QSlider(Qt::Horizontal);
	gain_->setRange((int)(kMinGainDb * kGainSteps), (int)(kMaxGainDb * kGainSteps));
	gainLabel_ = new QLabel(gainText(kMaxGainDb));
	gainLabel_->setMinimumWidth(gainLabel_->sizeHint().width());
	auto *gainRow = new QHBoxLayout;
	gainRow->addWidget(gain_, 1);
	gainRow->addWidget(gainLabel_);
	form->addRow("Input gain", gainRow);
	gain_->setToolTip("Brings a quiet or hot line up or down for everything audio-reactive. Aim the peaks "
			  "into the yellow; red means it clips.");

	offset_ = new QDoubleSpinBox;
	offset_->setRange(kMinOffsetMs, kMaxOffsetMs);
	offset_->setDecimals(0);
	offset_->setSingleStep(5.0);
	offset_->setSuffix(" ms");
	offset_->setToolTip("Positive: visuals react later (the room hears the music after it reaches this input). "
			    "Negative: the beat clock runs earlier, to make up for projector and display lag; levels "
			    "cannot run ahead of the audio. Raising a positive offset pauses levels and visualizers once, for the time added; lowering it skips ahead.");
	form->addRow("Visual offset", offset_);

	pair_ = new QComboBox;
	pair_->addItem(QString::fromStdString(channelPairLabel(kAllChannels)), kAllChannels);
	for (int pair = 0; pair < kMaxChannelPairs; ++pair) {
		pair_->addItem(QString("Inputs %1").arg(QString::fromStdString(channelPairLabel(pair))), pair);
	}
	pairNote_ = new QLabel;
	pairNote_->setWordWrap(true);
	auto *pairBox = new QVBoxLayout;
	pairBox->setSpacing(2);
	pairBox->addWidget(pair_);
	pairBox->addWidget(pairNote_);
	form->addRow("Channels", pairBox);

	mode_ = new QComboBox;
	for (ChannelMode mode : {ChannelMode::Stereo, ChannelMode::Mono, ChannelMode::Left, ChannelMode::Right}) {
		mode_->addItem(channelModeLabel(mode), channelModeKey(mode));
	}
	mode_->setToolTip("Mono sums a mono booth out wired to both inputs. Left or right only uses one cable "
			  "without halving its level.");
	form->addRow("Stereo / mono", mode_);

	connect(gain_, &QSlider::valueChanged, this, [this](int v) {
		gainLabel_->setText(gainText((double)v / kGainSteps));
		store();
	});
	connect(offset_, &QDoubleSpinBox::valueChanged, this, [this]() { store(); });
	connect(pair_, &QComboBox::activated, this, [this]() { store(); });
	connect(mode_, &QComboBox::activated, this, [this]() { store(); });

	timer_ = new QTimer(this);
	timer_->setInterval(1000 / kMeterHz);
	connect(timer_, &QTimer::timeout, this, [this]() { tick(); });

	// A slider drag applies every step at once but writes the file once.
	saveTimer_ = new QTimer(this);
	saveTimer_->setSingleShot(true);
	saveTimer_->setInterval(500);
	connect(saveTimer_, &QTimer::timeout, this, [this]() {
		if (feed_) {
			feed_->save();
		}
	});
}

InputPanel::~InputPanel()
{
	release();
}

void InputPanel::release()
{
	flushSave();
	if (feed_) {
		feed_->closeMeter(meterId_);
	}
	meterId_ = 0;
	feed_.reset();
}

void InputPanel::flushSave()
{
	if (saveTimer_ && saveTimer_->isActive()) {
		saveTimer_->stop();
		if (feed_) {
			feed_->save();
		}
	}
}

void InputPanel::setKey(const std::string &key)
{
	// Keeps the feed running while the panel is shown: the meter moves
	// even before anything else uses the input.
	// The new one first: re-picking the same input must not close it
	// (and its device) in between.
	auto next = Feed::acquire(key);
	release();
	feed_ = std::move(next);
	meterId_ = feed_->openMeter();
	load();
	timer_->start();
}

void InputPanel::clear()
{
	timer_->stop();
	release();
}

void InputPanel::load()
{
	loading_ = true;
	const InputConfig config = feed_->config();
	gain_->setValue((int)std::lround(config.gainDb * kGainSteps));
	gainLabel_->setText(gainText(config.gainDb));
	offset_->setValue(config.offsetMs);
	pair_->setCurrentIndex(std::max(0, pair_->findData(config.channelPair)));
	mode_->setCurrentIndex(std::max(0, mode_->findData(channelModeKey(config.mode))));
	loading_ = false;
	tick();
}

void InputPanel::store()
{
	if (loading_ || !feed_) {
		return;
	}
	InputConfig config;
	config.gainDb = (double)gain_->value() / kGainSteps;
	config.offsetMs = offset_->value();
	config.channelPair = pair_->currentData().toInt();
	config.mode = channelModeFromKey(mode_->currentData().toString().toUtf8().constData());
	feed_->setConfig(config, false);
	saveTimer_->start();
}

void InputPanel::tick()
{
	if (!feed_) {
		return;
	}
	meter_->push(feed_->takeLevels(meterId_), 1.0 / kMeterHz);
	status_->setText(QString::fromStdString(feed_->statusText()));
	const int pair = pair_->currentData().toInt();
	QString note;
	if (pair > 0 && feed_->channelsPending()) {
		note = QString("Checking which channels the device has; inputs %1 follow once it has opened.")
			       .arg(QString::fromStdString(channelPairLabel(pair)));
	} else if (pair > 0 && !feed_->pairAvailable()) {
		note = QString("OBS delivers %1 channel(s) here, so inputs %2 are mixed into 1/2. See \"Line-in "
			       "from a DJ mixer\" in the guide.")
			       .arg(feed_->channels())
			       .arg(QString::fromStdString(channelPairLabel(pair)));
	}
	pairNote_->setText(note);
	pairNote_->setVisible(!note.isEmpty());
}

// --- Dialog -------------------------------------------------------------------------

void openInputDialog(QWidget *parent, const std::string &key)
{
	QDialog dialog(parent);
	auto feed = Feed::acquire(key);
	dialog.setWindowTitle(QString("Audio input: %1").arg(QString::fromStdString(feed->displayName())));
	auto *layout = new QVBoxLayout(&dialog);
	auto *intro = new QLabel("These settings belong to the input, so every visualizer, beat detector and "
				 "modulation listening to it shares them.");
	intro->setWordWrap(true);
	layout->addWidget(intro);
	auto *panel = new InputPanel;
	panel->setKey(key);
	layout->addWidget(panel);
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
	QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	layout->addWidget(buttons);
	dialog.resize(440, dialog.sizeHint().height());
	dialog.exec();
}

} // namespace pm::audio
