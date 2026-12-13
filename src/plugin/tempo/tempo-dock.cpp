#include "plugin/tempo/tempo-dock.hpp"

#include "plugin/tempo/tempo-service.hpp"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace pm::tempo {

// One box per beat of the bar; the current beat lights up and fades over
// the beat, so the phase is readable at a glance.
class BeatIndicator : public QWidget {
public:
	explicit BeatIndicator(QWidget *parent = nullptr) : QWidget(parent)
	{
		setMinimumHeight(18);
		setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
	}

	void setState(int quantum, int beatInBar, double phase, bool live)
	{
		if (quantum == quantum_ && beatInBar == beat_ && std::abs(phase - phase_) < 0.02 && live == live_) {
			return;
		}
		quantum_ = std::max(1, quantum);
		beat_ = beatInBar;
		phase_ = phase;
		live_ = live;
		update();
	}

	QSize sizeHint() const override { return {160, 18}; }

protected:
	void paintEvent(QPaintEvent *) override
	{
		QPainter p(this);
		p.setRenderHint(QPainter::Antialiasing);
		const int gap = 3;
		const double w = (width() - gap * (quantum_ - 1)) / (double)quantum_;
		const QColor accent = live_ ? QColor(80, 200, 120) : QColor(90, 150, 220);
		for (int i = 0; i < quantum_; ++i) {
			const QRectF box(i * (w + gap), 0, w, height());
			// The unlit boxes are a faint tint of the text colour, which shows
			// on light and dark themes alike.
			QColor fill = palette().color(QPalette::Text);
			fill.setAlphaF(0.15f);
			if (i == beat_) {
				// Bright on the beat, fading over it.
				fill = accent;
				fill.setAlphaF((float)(1.0 - phase_ * 0.7));
			}
			p.setPen(Qt::NoPen);
			p.setBrush(fill);
			p.drawRoundedRect(box, 2, 2);
			if (i == 0) {
				// Beat 1 of the bar is marked.
				p.setBrush(palette().color(QPalette::Text));
				p.drawEllipse(box.center(), 2, 2);
			}
		}
	}

private:
	int quantum_ = kDefaultQuantum;
	int beat_ = 0;
	double phase_ = 0.0;
	bool live_ = false;
};

namespace {

constexpr double kDockNudgeBeats = 0.05;

QPushButton *button(const QString &text, const QString &tip)
{
	auto *b = new QPushButton(text);
	b->setToolTip(tip);
	return b;
}

} // namespace

TempoDock::TempoDock(QWidget *parent) : QWidget(parent)
{
	auto *root = new QVBoxLayout(this);

	auto *top = new QHBoxLayout;
	bpm_ = new QLabel("---.-");
	// A style sheet, not setFont: OBS's theme sets label fonts by style
	// sheet, which wins over a widget font.
	bpm_->setStyleSheet("font-size: 24pt; font-weight: bold;");
	bpm_->setToolTip("Tempo in beats per minute");
	source_ = new QLabel;
	source_->setToolTip("The input driving the clock");
	auto *bpmColumn = new QVBoxLayout;
	bpmColumn->addWidget(bpm_);
	bpmColumn->addWidget(source_);
	top->addLayout(bpmColumn);
	beats_ = new BeatIndicator;
	top->addWidget(beats_, 1, Qt::AlignVCenter);
	root->addLayout(top);

	auto *buttons = new QHBoxLayout;
	auto *tap = button("Tap", "Tap the beat. The first tap of a series is beat 1 of the bar. While an external "
				  "input drives the clock, a tap only marks beat 1.");
	tap->setMinimumWidth(64);
	auto *resync = button("Resync", "Now is beat 1 of the bar");
	auto *back = button("<", "Nudge the beat back");
	auto *forward = button(">", "Nudge the beat forward");
	back->setAutoRepeat(true);
	forward->setAutoRepeat(true);
	buttons->addWidget(tap, 1);
	buttons->addWidget(resync);
	buttons->addWidget(back);
	buttons->addWidget(forward);
	root->addLayout(buttons);

	auto *form = new QFormLayout;
	mode_ = new QComboBox;
	mode_->addItem("Auto", QString("auto"));
	for (int i = 0; i < kSourceCount; ++i) {
		mode_->addItem(sourceLabel((Source)i), QString(sourceKey((Source)i)));
	}
	mode_->setToolTip("Auto follows the first live input in this order: Pro DJ Link, Ableton Link, MIDI "
			  "clock, audio. When none is live, the internal tempo carries on from the last tempo.");
	form->addRow("Follow", mode_);

	auto *tempoRow = new QHBoxLayout;
	internalBpm_ = new QDoubleSpinBox;
	internalBpm_->setRange(kMinBpm, kMaxBpm);
	internalBpm_->setDecimals(1);
	internalBpm_->setSingleStep(0.1);
	internalBpm_->setKeyboardTracking(false);
	internalBpm_->setToolTip("The internal tempo, used when no external input drives the clock");
	quantum_ = new QSpinBox;
	quantum_->setRange(1, kMaxQuantum);
	quantum_->setSuffix(" beats/bar");
	tempoRow->addWidget(internalBpm_, 1);
	tempoRow->addWidget(quantum_);
	form->addRow("Internal", tempoRow);

	launch_ = new QComboBox;
	launch_->addItem("Immediately", 0.0);
	launch_->addItem("Next beat", 1.0);
	launch_->addItem("Next 2 beats", 2.0);
	launch_->addItem("Next bar", -1.0);
	launch_->addItem("Next 2 bars", -2.0);
	launch_->addItem("Next 4 bars", -4.0);
	launch_->setToolTip("Snapshot recalls wait for this boundary, so changes land on the beat");
	form->addRow("Launch", launch_);
	root->addLayout(form);

	auto *inputsBox = new QGroupBox("Inputs");
	inputRows_ = new QVBoxLayout(inputsBox);
	root->addWidget(inputsBox);

	auto *settings = button("Settings...", "Set up tempo inputs");
	auto *settingsRow = new QHBoxLayout;
	settingsRow->addStretch();
	settingsRow->addWidget(settings);
	root->addLayout(settingsRow);
	root->addStretch();

	connect(tap, &QPushButton::pressed, this, [] {
		if (Service *s = Service::instance()) {
			s->tap();
		}
	});
	connect(resync, &QPushButton::clicked, this, [] {
		if (Service *s = Service::instance()) {
			s->resync();
		}
	});
	connect(back, &QPushButton::clicked, this, [] {
		if (Service *s = Service::instance()) {
			s->nudge(-kDockNudgeBeats);
		}
	});
	connect(forward, &QPushButton::clicked, this, [] {
		if (Service *s = Service::instance()) {
			s->nudge(kDockNudgeBeats);
		}
	});
	connect(mode_, &QComboBox::currentIndexChanged, this, [this] {
		if (Service *s = Service::instance()) {
			s->setMode(sourceFromKey(mode_->currentData().toString().toStdString()));
			s->saveSettings();
		}
	});
	connect(internalBpm_, &QDoubleSpinBox::valueChanged, this, [](double bpm) {
		if (Service *s = Service::instance()) {
			s->setInternalBpm(bpm);
		}
	});
	connect(quantum_, &QSpinBox::valueChanged, this, [](int quantum) {
		if (Service *s = Service::instance()) {
			s->setQuantum(quantum);
			s->saveSettings();
		}
	});
	connect(launch_, &QComboBox::currentIndexChanged, this, [this] {
		if (Service *s = Service::instance()) {
			s->setLaunchQuantize(launch_->currentData().toDouble());
			s->saveSettings();
		}
	});
	connect(settings, &QPushButton::clicked, this, &TempoDock::openSettings);

	if (Service *s = Service::instance()) {
		const std::optional<Source> mode = s->mode();
		const int index = mode_->findData(QString(mode ? sourceKey(*mode) : "auto"));
		QSignalBlocker blockMode(mode_);
		mode_->setCurrentIndex(std::max(0, index));
		QSignalBlocker blockQuantum(quantum_);
		quantum_->setValue(s->quantum());
		QSignalBlocker blockLaunch(launch_);
		launch_->setCurrentIndex(std::max(0, launch_->findData(s->launchQuantize())));
	}
	rebuildInputRows();

	// Repaint at display-ish rate while visible; the timer stops when the
	// dock is hidden, so a closed dock costs nothing.
	timer_ = new QTimer(this);
	timer_->setInterval(33);
	connect(timer_, &QTimer::timeout, this, &TempoDock::refresh);
	timer_->start();
}

void TempoDock::rebuildInputRows()
{
	Service *s = Service::instance();
	if (!s) {
		return;
	}
	for (const auto &input : s->inputs()) {
		auto *row = new QHBoxLayout;
		auto *light = new QLabel(QString::fromUtf8("●"));
		auto *name = new QLabel(sourceLabel(input->source()));
		auto *text = new QLabel;
		text->setTextInteractionFlags(Qt::TextSelectableByMouse);
		text->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
		row->addWidget(light);
		row->addWidget(name);
		row->addWidget(text, 1);
		inputRows_->addLayout(row);
		rows_.push_back({(int)input->source(), light, text});
	}
	if (rows_.empty()) {
		inputRows_->addWidget(new QLabel("No inputs are built into this version."));
	}
}

void TempoDock::refresh()
{
	if (!isVisible()) {
		return;
	}
	Service *s = Service::instance();
	if (!s) {
		return;
	}
	const Snapshot snap = s->snapshot();
	bpm_->setText(QString::number(snap.bpm, 'f', 1));
	QString sourceText = sourceLabel(snap.source);
	if (!snap.playing) {
		sourceText += " (stopped)";
	}
	source_->setText(sourceText);
	beats_->setState(snap.quantum, snap.beatInBar(), snap.beatPhase(), snap.source != Source::Internal);

	internalBpm_->setEnabled(snap.source == Source::Internal);
	if (!internalBpm_->hasFocus()) {
		QSignalBlocker block(internalBpm_);
		internalBpm_->setValue(snap.source == Source::Internal ? snap.bpm : s->internalBpm());
	}
	if (!quantum_->hasFocus() && quantum_->value() != snap.quantum) {
		QSignalBlocker block(quantum_);
		quantum_->setValue(snap.quantum);
	}

	for (const InputRow &row : rows_) {
		const auto source = (Source)row.source;
		const bool live = s->live(source);
		const bool driving = snap.source == source;
		row.light->setStyleSheet(driving ? "color: rgb(80,200,120);"
					 : live  ? "color: rgb(220,180,60);"
						 : "color: palette(mid);");
		row.light->setToolTip(driving ? "Driving the clock" : live ? "Live" : "Not heard");
		std::string status;
		if (TempoInput *in = s->input(source)) {
			status = in->statusText();
		}
		row.text->setText(QString::fromStdString(status));
	}
}

void TempoDock::openSettings()
{
	showTempoSettings(this);
}

void showTempoSettings(QWidget *parent)
{
	static QPointer<QDialog> dialog;
	if (dialog) {
		dialog->raise();
		dialog->activateWindow();
		return;
	}
	Service *s = Service::instance();
	if (!s) {
		return;
	}
	dialog = new QDialog(parent ? parent->window() : nullptr);
	dialog->setAttribute(Qt::WA_DeleteOnClose);
	dialog->setWindowTitle("Tempo Settings");
	auto *root = new QVBoxLayout(dialog);

	auto *scroll = new QScrollArea;
	scroll->setWidgetResizable(true);
	auto *content = new QWidget;
	auto *sections = new QVBoxLayout(content);
	for (const auto &input : s->inputs()) {
		auto *box = new QGroupBox(sourceLabel(input->source()));
		auto *layout = new QVBoxLayout(box);
		QWidget *widget = input->createSettingsWidget(s->inputSettings(input->source()), box);
		if (widget) {
			layout->addWidget(widget);
		} else {
			layout->addWidget(new QLabel("No settings."));
		}
		sections->addWidget(box);
	}
	if (s->inputs().empty()) {
		sections->addWidget(new QLabel("No tempo inputs are built into this version."));
	}
	sections->addStretch();
	scroll->setWidget(content);
	root->addWidget(scroll);

	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
	QObject::connect(buttons, &QDialogButtonBox::rejected, dialog.data(), &QDialog::close);
	root->addWidget(buttons);
	dialog->resize(480, 520);
	dialog->show();
}

} // namespace pm::tempo
