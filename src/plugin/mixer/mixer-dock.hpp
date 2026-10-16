#pragma once

#include "core/midi.hpp"

#include <QImage>
#include <QPointer>
#include <QString>
#include <QWidget>

#include <memory>
#include <string>
#include <vector>

class QCheckBox;
class QGridLayout;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QMenu;
class QToolButton;
class QPushButton;
class QScrollArea;
class QShortcut;
class QSlider;
class QStackedWidget;
class QTimer;
class QVBoxLayout;

namespace pm {

class ChannelManager;
class MidiRouter;
class PreviewAtlas;
class MixerLane;
class LibraryTile;

// The VJ Mixer dock: a snapshot bar, one lane per channel (pre-fader live
// preview, source picker, fader and hue synced both ways with MIDI, grid,
// distort, chroma key, blend, mute, fit and media transport), a master strip, and a
// library of live source tiles to drag onto lanes.
class MixerDock : public QWidget {
	Q_OBJECT

public:
	MixerDock(ChannelManager *mixer, MidiRouter *midi, QWidget *parent = nullptr);
	~MixerDock() override;

	// The latest atlas frame; previews paint their slice of it.
	const QImage &frame() const { return frame_; }
	// Number of the atlas readback frame() holds; a request change shows
	// from two readbacks later.
	uint64_t atlasFrame() const;

	int selectedChannel() const { return selected_; }
	void selectChannel(int channel);
	void loadIntoSelected(const std::string &uuid);
	// Lets the lane's preview pick its key colour (or stops it).
	void pickKeyColor(int channel, bool picking);

	// Library management, also used by the tiles.
	const std::string &selectedSource() const { return selectedSource_; }
	void selectLibrarySource(const std::string &uuid);
	void showLibraryMenu(const std::string &uuid, const QPoint &globalPos);

	// MIDI learn on a control: right-click offers "Learn MIDI" for each
	// target, and a dot plus the tooltip show what drives it. With
	// `menu` false only the dot and tooltip are added (the widget has its
	// own context menu, which calls addMidiActions).
	struct MidiHookTarget {
		QString label; // "" for a single target
		midi::Target target;
	};
	void attachMidi(QWidget *widget, std::vector<MidiHookTarget> targets, bool menu = true);
	void addMidiActions(QMenu *menu, const std::vector<MidiHookTarget> &targets);
	MidiRouter *midi() const { return midi_; }

protected:
	void showEvent(QShowEvent *event) override;
	void hideEvent(QHideEvent *event) override;
	bool eventFilter(QObject *watched, QEvent *event) override;

private:
	void onStructureChanged();
	void rebuildLanes();
	void updateLanePreviews();
	void updateEscapes();
	bool anyPicking() const;
	void rebuildLibrary();
	void layoutLibrary(bool force);
	void refreshControls();
	void rebuildMaster();
	void refreshMaster();
	void rebuildSnapshots();
	void updatePreviewRequests();
	void updateShowing();
	void openSettings();
	void runSetup(bool fromExisting);
	void populateAddMenu();
	void removeFromLibrary(const std::string &uuid);
	void renameSource(const std::string &uuid);
	void updateLibraryButtons();
	void refreshMidi();
	void refreshMidiStatus();
	void openMidiDialog();

	ChannelManager *mixer_;
	MidiRouter *midi_;
	std::unique_ptr<PreviewAtlas> atlas_;
	QImage frame_;
	uint64_t lastFrame_ = 0;
	QTimer *repaintTimer_;
	QTimer *hideTimer_;
	bool dockVisible_ = false;
	bool libraryHeightSet_ = false;
	int selected_ = 1;

	QStackedWidget *pages_;
	QLabel *setupStatus_;
	QHBoxLayout *snapshotBar_;
	QHBoxLayout *lanesLayout_;
	std::vector<MixerLane *> lanes_;
	QShortcut *learnEscape_ = nullptr; // anywhere in OBS: cancels MIDI learn (and a pick)
	QShortcut *pickEscape_ = nullptr;  // focus in the dock: cancels a key colour pick
	std::vector<int> laneOrder_;

	QVBoxLayout *masterRows_;
	std::vector<std::string> masterNames_;
	QSlider *masterFader_;
	QPushButton *blackout_;
	QLabel *statusLabel_;

	struct MidiHook {
		QPointer<QWidget> widget;
		QPointer<QLabel> dot;
		QString baseTip;
		std::vector<MidiHookTarget> targets;
	};
	std::vector<MidiHook> midiHooks_;
	QWidget *learnBanner_;
	QLabel *learnText_;
	QTimer *learnedTimer_;
	QWidget *bankBox_;
	QLabel *bankLabel_;
	QLabel *midiStatus_;

	QScrollArea *libraryScroll_;
	QWidget *libraryHost_;
	int libraryColumns_ = 0;
	QGridLayout *libraryGrid_;
	QLineEdit *libraryFilter_;
	QCheckBox *liveLibrary_;
	std::vector<LibraryTile *> tiles_;
	std::string selectedSource_;
	QLabel *libraryEmpty_;
	QMenu *addMenu_;
	QToolButton *removeButton_;
	QToolButton *propertiesButton_;
	QToolButton *filtersButton_;
	std::vector<std::string> libraryKeys_; // uuid + name, to skip needless rebuilds
};

} // namespace pm
