#include "plugin/onboarding/setup-wizard.hpp"

#include "core/tempo.hpp"
#include "plugin/dock-layouts.hpp"
#include "plugin/midi/midi-input.hpp"
#include "plugin/mixer/channel-manager.hpp"
#include "plugin/module-paths.hpp"
#include "plugin/tempo/tempo-service.hpp"

#include <obs-frontend-api.h>
#include <obs-module.h>
#include <util/config-file.h>
#include <obs.hpp>

#include <QAbstractButton>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QDockWidget>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QRadioButton>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QWizard>
#include <QWizardPage>

#include <algorithm>
#include <string>
#include <vector>

namespace pm::onboarding {

namespace {

constexpr const char *kSection = "ProjectionMapping";
constexpr const char *kShownKey = "SetupWizardShown";
constexpr const char *kClipFolderKey = "ClipFolder";
constexpr const char *kShaderFilterUrl = "https://github.com/exeldro/obs-shaderfilter/releases/latest";
constexpr int kMaxClipsToAdd = 24;

QString kVideoFilters()
{
	return "*.mov *.mp4 *.m4v *.mkv *.webm *.avi *.mxf *.mpg *.ts";
}

// Video files in a folder (not below it), by name.
QStringList videoFilesIn(const QString &folder)
{
	QStringList result;
	if (folder.isEmpty()) {
		return result;
	}
	const QDir dir(folder);
	for (const QFileInfo &info : dir.entryInfoList(kVideoFilters().split(' '), QDir::Files, QDir::Name | QDir::IgnoreCase)) {
		result << info.absoluteFilePath();
	}
	return result;
}

// Audio sources in the collection, global ones (Desktop Audio, Mic/Aux)
// included: {name, uuid}.
std::vector<std::pair<QString, QString>> audioSources()
{
	std::vector<std::pair<QString, QString>> sources;
	obs_enum_sources(
		[](void *param, obs_source_t *source) {
			if ((obs_source_get_output_flags(source) & OBS_SOURCE_AUDIO) && !obs_source_is_group(source)) {
				static_cast<std::vector<std::pair<QString, QString>> *>(param)->emplace_back(
					QString::fromUtf8(obs_source_get_name(source)),
					QString::fromUtf8(obs_source_get_uuid(source)));
			}
			return true;
		},
		&sources);
	std::sort(sources.begin(), sources.end(), [](const auto &a, const auto &b) {
		return a.first.compare(b.first, Qt::CaseInsensitive) < 0;
	});
	return sources;
}

QStringList midiPorts()
{
	QStringList result;
	midi::MidiInput lister([](const std::string &, const midi::Message &) {}, nullptr);
	for (const std::string &port : lister.availablePorts()) {
		result << QString::fromStdString(port);
	}
	return result;
}

QLabel *wrapped(const QString &text)
{
	auto *label = new QLabel(text);
	label->setWordWrap(true);
	label->setTextFormat(Qt::RichText);
	label->setOpenExternalLinks(true);
	return label;
}

// The mixer's default grid and distort shader paths belong to its author's
// computer. When they are missing, use the ones that come with the plugin.
void useBundledShaders(ChannelManager *mixer)
{
	MixerSettings settings = mixer->state().settings;
	bool changed = false;
	auto fix = [&changed](std::string &path, const char *bundled) {
		if (QFileInfo::exists(QString::fromStdString(path))) {
			return;
		}
		const QString file = moduleDataPath(bundled);
		if (!file.isEmpty()) {
			path = file.toStdString();
			changed = true;
		}
	};
	fix(settings.gridShader, "shaders/pm-grid.shader");
	fix(settings.distortShader, "shaders/pm-distort.shader");
	if (changed) {
		mixer->setSettings(settings);
	}
}

// A solid-colour source that pulses with the beat: the demo set.
OBSSource makeDemoSource(const std::string &name, uint32_t colorAbgr, const char *shape, double rateBeats, double low,
			 double high)
{
	obs_video_info video{};
	obs_get_video_info(&video);
	OBSDataAutoRelease settings = obs_data_create();
	obs_data_set_int(settings, "color", colorAbgr);
	obs_data_set_int(settings, "width", video.base_width ? video.base_width : 1920);
	obs_data_set_int(settings, "height", video.base_height ? video.base_height : 1080);
	OBSSource source = obs_source_create("color_source", ChannelManager::uniqueSourceName(name).c_str(), settings,
					     nullptr);
	if (!source) {
		return source;
	}
	OBSDataAutoRelease filterSettings = obs_data_create();
	obs_data_set_string(filterSettings, "target", "opacity");
	obs_data_set_string(filterSettings, "shape", shape);
	obs_data_set_double(filterSettings, "rate", rateBeats);
	obs_data_set_double(filterSettings, "low", low);
	obs_data_set_double(filterSettings, "high", high);
	OBSSourceAutoRelease filter = obs_source_create_private("pm_beat_modulate", "Beat Modulate", filterSettings);
	if (filter) {
		obs_source_filter_add(source, filter);
	}
	return source;
}

class SetupWizard : public QWizard {
public:
	SetupWizard(ChannelManager *mixer, QMainWindow *mainWindow) : QWizard(mainWindow), mixer_(mixer), window_(mainWindow)
	{
		setAttribute(Qt::WA_DeleteOnClose);
		setWindowTitle("Projection Mapping: Quick Setup");
		setWizardStyle(QWizard::ModernStyle);
		setOption(QWizard::NoBackButtonOnStartPage);
		setOption(QWizard::HaveHelpButton, false);
		setButtonText(QWizard::FinishButton, "Set me up");
		resize(640, 520);

		addPage(welcomePage());
		addPage(mixerPage());
		addPage(audioPage());
		addPage(tempoPage());
		addPage(clipsPage());
		addPage(demoPage());
	}

	void done(int result) override
	{
		// closeSetupWizard can close the wizard while one of the message
		// boxes below waits: that inner call finishes it, so the outer one
		// must not finish it again.
		if (finished_) {
			return;
		}
		if (result == QDialog::Accepted) {
			QString report;
			if (!apply(&report)) {
				QMessageBox::warning(this, "Quick Setup", report);
				return; // stay open so the choice can change
			}
			// The wizard's child (not the main window's), so that closing
			// the wizard also closes it.
			QMessageBox::information(this, "Quick Setup", report);
			if (finished_) {
				return;
			}
		}
		finished_ = true;
		QWizard::done(result);
	}

	// OBS is closing: dismiss a waiting message box, then cancel.
	void closeForExit()
	{
		for (QMessageBox *box : findChildren<QMessageBox *>()) {
			box->reject();
		}
		close();
	}

private:
	QWizardPage *page(const QString &title, const QString &subtitle)
	{
		auto *p = new QWizardPage;
		p->setTitle(title);
		p->setSubTitle(subtitle);
		return p;
	}

	QWizardPage *welcomePage()
	{
		auto *p = page("Welcome", "Five quick questions, then you are ready to mix. Nothing changes until you press "
					  "\"Set me up\" on the last page, and you can run this again any time from "
					  "Tools > Projection Mapping Setup Wizard.");
		auto *layout = new QVBoxLayout(p);
		layout->addWidget(wrapped(
			"<p>This plugin adds a <b>VJ Mixer</b> to OBS: a set of channels you load videos and "
			"generative visuals into, with faders, effects and snapshots, controlled by your MIDI "
			"controller. A <b>beat clock</b> follows your DJ software or gear so the visuals move in "
			"time, and <b>Projection Mapping</b> sends parts of the picture to projectors and screens.</p>"
			"<p>Your existing scenes and sources are never changed or removed.</p>"));
		if (!mixer_->shaderFilterAvailable()) {
			auto *box = new QWidget;
			auto *row = new QVBoxLayout(box);
			row->setContentsMargins(0, 0, 0, 0);
			row->addWidget(wrapped("<p><b>Optional:</b> the Grid and Distort effects need the free "
					       "<i>obs-shaderfilter</i> plugin, which is not installed. You can add it "
					       "later and restart OBS; everything else works without it.</p>"));
			auto *get = new QPushButton("Get obs-shaderfilter...");
			connect(get, &QPushButton::clicked, this,
				[] { QDesktopServices::openUrl(QUrl(kShaderFilterUrl)); });
			row->addWidget(get, 0, Qt::AlignLeft);
			layout->addWidget(box);
		}
		layout->addStretch();
		return p;
	}

	QWizardPage *mixerPage()
	{
		auto *p = page("1. The VJ Mixer", "Channels and docks.");
		auto *layout = new QVBoxLayout(p);
		if (mixer_->configured()) {
			layout->addWidget(wrapped("The VJ Mixer is already set up in this scene collection, so its "
						  "scenes stay as they are."));
		} else {
			layout->addWidget(wrapped(QString("Adds a mix scene called <b>%1</b> with %2 empty channels "
						      "(CH 1, CH 2, ...) and a <b>VJ Library</b> scene. The picture "
						      "going out of OBS is not changed: you switch to the mix scene when "
						      "you are ready.")
						      .arg(QString::fromStdString(mixer_->state().settings.mixScene))
						      .arg(mixer_->state().settings.channelCount)));
		}
		arrange_ = new QCheckBox("Arrange the plugin's docks (VJ Mixer, Library, Master, Tempo, Projection Mapping)");
		arrange_->setChecked(true);
		arrange_->setToolTip("Only moves this plugin's docks. Tools > Dock Layouts > Restore Previous Layout undoes it.");
		layout->addWidget(arrange_);
		layout->addWidget(wrapped("<small>OBS's own docks stay where they are. "
					  "Tools &gt; Dock Layouts &gt; Restore Previous Layout undoes this.</small>"));
		layout->addStretch();
		return p;
	}

	QWizardPage *audioPage()
	{
		auto *p = page("2. Music for the beat", "Which audio should OBS listen to to find the beat?");
		auto *layout = new QVBoxLayout(p);
		layout->addWidget(wrapped("Pick the audio that carries your music: your DJ mixer's line-in, "
					  "<i>Desktop Audio</i> if you play music on this computer, or a microphone in the "
					  "room. OBS finds the beat in it (it needs about 8 seconds of music). If your DJ "
					  "software shares its tempo instead (next page), you can leave this on "
					  "<i>None</i>."));
		audio_ = new QComboBox;
		audio_->addItem("None (don't listen)", QString());
		const auto sources = audioSources();
		for (const auto &[name, uuid] : sources) {
			audio_->addItem(name, uuid);
		}
		if (sources.empty()) {
			layout->addWidget(wrapped("<small>OBS has no audio sources yet. Add an <i>Audio Input Capture</i> "
						  "(line-in or microphone) or set up desktop audio in Settings &gt; Audio, "
						  "then run this wizard again.</small>"));
		}
		// Desktop Audio is the common case for a first try.
		for (int i = 0; i < audio_->count(); ++i) {
			if (audio_->itemText(i).contains("Desktop", Qt::CaseInsensitive)) {
				audio_->setCurrentIndex(i);
				break;
			}
		}
		layout->addWidget(audio_);
		layout->addStretch();
		return p;
	}

	QWizardPage *tempoPage()
	{
		auto *p = page("3. Tempo", "Where should the tempo come from?");
		auto *layout = new QVBoxLayout(p);
		struct Choice {
			const char *label;
			const char *help;
		};
		const Choice choices[] = {
			{"rekordbox on this computer",
			 "In rekordbox, turn on <b>LINK</b> (top bar), then press the <b>LINK</b> button on each deck you "
			 "play. OBS joins the same Ableton Link session and follows the tempo and the beat. (Pro DJ Link "
			 "cannot be used on the same computer as rekordbox: it holds the network ports.)"},
			{"CDJs / XDJs on the network (OBS on another computer)",
			 "Uses Pro DJ Link. Connect this computer to the players' network, and allow OBS through the "
			 "firewall when asked. The players only send beats while playing tracks analysed by rekordbox."},
			{"Another Ableton Link app (Ableton Live, Traktor, Serato, a phone app)",
			 "Turn on Link in that app. Apps on the same network then share their tempo."},
			{"A MIDI clock (DJ mixer, drum machine, DAW)", "Choose the MIDI input that sends clock:"},
			{"Only the music I picked (listen for the beat)",
			 "Works with any music source. It needs a few seconds to lock on, and a clear kick drum."},
			{"None for now (I'll tap the tempo)",
			 "Use <b>Tap</b> in the Tempo dock, or let the 120 BPM internal clock run."},
		};
		int index = 0;
		for (const Choice &choice : choices) {
			auto *radio = new QRadioButton(choice.label);
			tempoChoices_.push_back(radio);
			layout->addWidget(radio);
			auto *help = wrapped(QString("<small>%1</small>").arg(choice.help));
			help->setContentsMargins(24, 0, 0, 4);
			help->setVisible(false);
			tempoHelp_.push_back(help);
			layout->addWidget(help);
			if (index == 3) {
				midiPort_ = new QComboBox;
				midiPort_->setContentsMargins(24, 0, 0, 0);
				midiPort_->addItems(midiPorts());
				if (midiPort_->count() == 0) {
					midiPort_->addItem("(no MIDI inputs found)");
					midiPort_->setEnabled(false);
				}
				midiPort_->setVisible(false);
				layout->addWidget(midiPort_);
			}
			connect(radio, &QRadioButton::toggled, this, [this] { updateTempoHelp(); });
			++index;
		}
		tempoChoices_[0]->setChecked(true);
		layout->addStretch();
		updateTempoHelp();
		return p;
	}

	void updateTempoHelp()
	{
		for (size_t i = 0; i < tempoChoices_.size(); ++i) {
			tempoHelp_[i]->setVisible(tempoChoices_[i]->isChecked());
		}
		if (midiPort_) {
			midiPort_->setVisible(tempoChoices_[3]->isChecked());
		}
	}

	QWizardPage *clipsPage()
	{
		auto *p = page("4. Your clips", "Where are your video loops?");
		auto *layout = new QVBoxLayout(p);
		layout->addWidget(wrapped(
			"Choose a folder of video files. They are added to the <b>VJ Library</b> as beat-locked "
			"<i>Clip</i> sources, ready to drag onto a channel. Intra-frame codecs such as HAP, ProRes or "
			"DNxHR work best; see the clips guide in the documentation. Skip this to add clips later."));
		auto *row = new QHBoxLayout;
		clipFolder_ = new QLineEdit;
		clipFolder_->setPlaceholderText("(none)");
		config_t *config = obs_frontend_get_user_config();
		if (config) {
			clipFolder_->setText(QString::fromUtf8(config_get_string(config, kSection, kClipFolderKey)));
		}
		auto *browse = new QPushButton("Browse...");
		row->addWidget(clipFolder_, 1);
		row->addWidget(browse);
		layout->addLayout(row);
		clipCount_ = new QLabel;
		layout->addWidget(clipCount_);
		connect(browse, &QPushButton::clicked, this, [this] {
			const QString dir = QFileDialog::getExistingDirectory(this, "Clip folder", clipFolder_->text());
			if (!dir.isEmpty()) {
				clipFolder_->setText(dir);
			}
		});
		connect(clipFolder_, &QLineEdit::textChanged, this, [this] { updateClipCount(); });
		updateClipCount();
		layout->addStretch();
		return p;
	}

	void updateClipCount()
	{
		const QString folder = clipFolder_->text().trimmed();
		if (folder.isEmpty()) {
			clipCount_->clear();
			return;
		}
		const int n = (int)videoFilesIn(folder).size();
		clipCount_->setText(n == 0 ? "No video files found in this folder."
					   : n > kMaxClipsToAdd
						   ? QString("%1 videos found; the first %2 will be added.").arg(n).arg(kMaxClipsToAdd)
						   : QString("%1 video(s) found; they will be added to the library.").arg(n));
	}

	QWizardPage *demoPage()
	{
		auto *p = page("5. A demo to start with", "So something moves straight away.");
		auto *layout = new QVBoxLayout(p);
		layout->addWidget(wrapped(
			"The demo set puts four colour layers into channels 1 to 4. Each one pulses on the beat "
			"at a different speed, so you can see the faders, the tempo and the previews working before "
			"you load your own clips. They stay in the library with the names <i>Demo: ...</i> and are "
			"easy to remove."));
		demo_ = new QCheckBox("Load the demo set into empty channels");
		demo_->setChecked(true);
		layout->addWidget(demo_);
		layout->addStretch();
		return p;
	}

	bool apply(QString *report)
	{
		QStringList done;

		// 1. The mixer, through the same code as the dock's "Set up...".
		if (!mixer_->configured()) {
			useBundledShaders(mixer_);
			QString setupReport;
			if (!mixer_->setUp(&setupReport)) {
				*report = "The VJ Mixer could not be set up:\n\n" + setupReport +
					  "\n\nYou can set it up in a new scene collection, or rename the scenes it names.";
				return false;
			}
			done << setupReport;
		} else {
			done << "The VJ Mixer was already set up; its scenes are unchanged.";
		}

		tempo::Service *tempoService = tempo::Service::instance();

		// 2. Audio for the beat detector.
		const QString audioUuid = audio_->currentData().toString();
		if (tempoService && !audioUuid.isEmpty()) {
			obs_data_set_string(tempoService->inputSettings(tempo::Source::Audio), "source_uuid",
					    audioUuid.toUtf8().constData());
			tempoService->applyInputSettings(tempo::Source::Audio);
			done << QString("Listening for the beat in \"%1\".").arg(audio_->currentText());
		}

		// 3. The tempo input.
		const int tempoChoice = selectedTempoChoice();
		if (tempoService) {
			switch (tempoChoice) {
			case 0:
			case 2:
				obs_data_set_bool(tempoService->inputSettings(tempo::Source::AbletonLink), "enabled", true);
				tempoService->applyInputSettings(tempo::Source::AbletonLink);
				done << (tempoChoice == 0 ? "Following Ableton Link. In rekordbox turn on LINK, and on each deck you play."
							  : "Following Ableton Link. Turn on Link in your DJ app to share its tempo.");
				break;
			case 1:
				obs_data_set_bool(tempoService->inputSettings(tempo::Source::ProDjLink), "enabled", true);
				tempoService->applyInputSettings(tempo::Source::ProDjLink);
				done << "Listening for Pro DJ Link players.";
				break;
			case 3:
				if (midiPort_->isEnabled()) {
					obs_data_set_string(tempoService->inputSettings(tempo::Source::MidiClock), "port",
							    midiPort_->currentText().toUtf8().constData());
					tempoService->applyInputSettings(tempo::Source::MidiClock);
					done << QString("Following MIDI clock from \"%1\".").arg(midiPort_->currentText());
				}
				break;
			default:
				break;
			}
		}

		// 4. Clips and 5. the demo set need the mixer's library.
		const QString folder = clipFolder_->text().trimmed();
		if (config_t *config = obs_frontend_get_user_config()) {
			config_set_string(config, kSection, kClipFolderKey, folder.toUtf8().constData());
		}
		if (mixer_->configured() && !folder.isEmpty()) {
			int added = 0;
			for (const QString &path : videoFilesIn(folder)) {
				if (added >= kMaxClipsToAdd) {
					break;
				}
				OBSDataAutoRelease settings = obs_data_create();
				obs_data_set_string(settings, "file", path.toUtf8().constData());
				OBSSourceAutoRelease source = obs_source_create(
					"pm_clip_source",
					ChannelManager::uniqueSourceName(QFileInfo(path).completeBaseName().toStdString()).c_str(),
					settings, nullptr);
				if (source) {
					mixer_->addToLibrary(source);
					++added;
				}
			}
			done << QString("Added %1 clip(s) to the VJ Library.").arg(added);
		}
		if (mixer_->configured() && demo_->isChecked()) {
			struct Demo {
				const char *name;
				uint32_t colour; // 0xAABBGGRR
				const char *shape;
				double rate, low, high;
			};
			const Demo demos[] = {
				{"Demo: Deep blue", 0xFF6A1A12, "triangle", 8.0, 35.0, 100.0},
				{"Demo: Magenta pulse", 0xFFB020E0, "pulse", 1.0, 0.0, 100.0},
				{"Demo: Cyan wave", 0xFFE0D020, "sine", 4.0, 0.0, 70.0},
				{"Demo: Bar flash", 0xFFFFFFFF, "pulse", 4.0, 0.0, 55.0},
			};
			int channel = 1;
			int loaded = 0;
			for (const Demo &demo : demos) {
				OBSSource source = makeDemoSource(demo.name, demo.colour, demo.shape, demo.rate, demo.low, demo.high);
				if (!source) {
					continue;
				}
				mixer_->addToLibrary(source);
				if (channel <= mixer_->shownCount() && mixer_->controls(channel).sourceUuid.empty()) {
					mixer_->assign(channel, obs_source_get_uuid(source));
					++loaded;
				}
				++channel;
			}
			done << QString("Loaded the demo set into %1 channel(s).").arg(loaded);
		}

		// 6. Docks.
		if (arrange_->isChecked()) {
			resetVjLayout(window_);
			if (QDockWidget *tempoDock = window_->findChild<QDockWidget *>("pm-tempo")) {
				if (QDockWidget *mapping = window_->findChild<QDockWidget *>("projection-mapping")) {
					window_->splitDockWidget(mapping, tempoDock, Qt::Vertical);
				} else {
					window_->addDockWidget(Qt::RightDockWidgetArea, tempoDock);
				}
				tempoDock->show();
			}
		} else {
			showSplitDocks(window_);
			if (QDockWidget *tempoDock = window_->findChild<QDockWidget *>("pm-tempo")) {
				tempoDock->show();
			}
		}
		if (config_t *config = obs_frontend_get_user_config()) {
			config_save_safe(config, "tmp", nullptr);
		}

		*report = "All set:\n\n" + done.join("\n") +
			  "\n\nNext: look at the lanes in the VJ Mixer dock (they preview each channel), drag a tile from "
			  "VJ Library onto a lane, and switch to the \"" +
			  QString::fromStdString(mixer_->state().settings.mixScene) + "\" scene when you want it on air.";
		return true;
	}

	int selectedTempoChoice() const
	{
		for (size_t i = 0; i < tempoChoices_.size(); ++i) {
			if (tempoChoices_[i]->isChecked()) {
				return (int)i;
			}
		}
		return 5;
	}

	ChannelManager *mixer_;
	QMainWindow *window_;
	QCheckBox *arrange_ = nullptr;
	QComboBox *audio_ = nullptr;
	std::vector<QRadioButton *> tempoChoices_;
	std::vector<QLabel *> tempoHelp_;
	QComboBox *midiPort_ = nullptr;
	QLineEdit *clipFolder_ = nullptr;
	QLabel *clipCount_ = nullptr;
	QCheckBox *demo_ = nullptr;
	bool finished_ = false;
};

QPointer<SetupWizard> openWizard;
// The first run's delayed check, while it waits.
QPointer<QTimer> pendingFirstRun;
// The first run's check still has to run (its timer may be cancelled by a
// collection change, then armed again).
bool firstRunDue = false;
QPointer<ChannelManager> firstRunMixer;
QPointer<QMainWindow> firstRunWindow;
// Set once OBS starts closing: from then on the wizard never opens.
bool closing = false;

// Pushes the first-run check back while a close of the main window is under
// way. If OBS goes on to close, SCRIPTING_SHUTDOWN cancels the check; if the
// close is refused (a prompt, outputs still stopping), it runs later.
class CloseWatcher : public QObject {
public:
	using QObject::QObject;

protected:
	bool eventFilter(QObject *watched, QEvent *event) override
	{
		if (event->type() == QEvent::Close && pendingFirstRun && pendingFirstRun->isActive()) {
			pendingFirstRun->start();
		}
		return QObject::eventFilter(watched, event);
	}
};

void runFirstRunCheck()
{
	if (closing || !firstRunDue) {
		return;
	}
	firstRunDue = false;
	ChannelManager *mixer = firstRunMixer;
	QMainWindow *window = firstRunWindow;
	blog(LOG_INFO, "[projection-mapping] first-run wizard check: mixer %s, configured %d", mixer ? "ok" : "gone",
	     mixer ? (int)mixer->configured() : -1);
	if (mixer && window && !mixer->configured()) {
		showSetupWizard(mixer, window);
	}
}

// The collection's saved mixer state is applied while it loads; the check
// waits a little past that.
void armFirstRunCheck()
{
	delete pendingFirstRun;
	if (closing || !firstRunDue || !firstRunWindow) {
		return;
	}
	QMainWindow *window = firstRunWindow;
	pendingFirstRun = new QTimer(window);
	pendingFirstRun->setSingleShot(true);
	pendingFirstRun->setInterval(1500);
	auto *watcher = new CloseWatcher(pendingFirstRun);
	window->installEventFilter(watcher);
	QObject::connect(pendingFirstRun, &QTimer::timeout, window, [] {
		pendingFirstRun->deleteLater();
		runFirstRunCheck();
	});
	pendingFirstRun->start();
}

} // namespace

void showSetupWizard(ChannelManager *mixer, QMainWindow *mainWindow)
{
	if (closing) {
		return;
	}
	if (openWizard) {
		openWizard->raise();
		openWizard->activateWindow();
		return;
	}
	if (!mixer || !mainWindow) {
		return;
	}
	openWizard = new SetupWizard(mixer, mainWindow);
	openWizard->show();
}

void showSetupWizardOnce(ChannelManager *mixer, QMainWindow *mainWindow)
{
	config_t *config = obs_frontend_get_user_config();
	if (!config || config_get_bool(config, kSection, kShownKey)) {
		return;
	}
	blog(LOG_INFO, "[projection-mapping] first run: the setup wizard opens shortly");
	// Used up even if nothing is shown below: someone who has set the mixer
	// up by hand does not need the tour.
	config_set_bool(config, kSection, kShownKey, true);
	config_save_safe(config, "tmp", nullptr);
	firstRunDue = true;
	firstRunMixer = mixer;
	firstRunWindow = mainWindow;
	armFirstRunCheck();
}

void setupWizardCollectionCleanup()
{
	// The mixer state is cleared until the next collection has loaded: a
	// check now would read it as "not set up".
	delete pendingFirstRun;
}

void setupWizardCollectionChanged()
{
	if (firstRunDue && !pendingFirstRun) {
		armFirstRunCheck();
	}
}

void closeSetupWizard()
{
	closing = true;
	delete pendingFirstRun;
	if (openWizard) {
		// Rejected: nothing is applied. WA_DeleteOnClose deletes it.
		openWizard->closeForExit();
	}
}

} // namespace pm::onboarding
