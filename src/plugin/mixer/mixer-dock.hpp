#pragma once

#include <QImage>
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
class QSlider;
class QStackedWidget;
class QTimer;
class QVBoxLayout;

namespace pm {

class ChannelManager;
class PreviewAtlas;
class MixerLane;
class LibraryTile;

// The VJ Mixer dock: a snapshot bar, one lane per channel (pre-fader live
// preview, source picker, fader and hue synced both ways with MIDI, grid,
// distort, blend, mute, fit and media transport), a master strip, and a
// library of live source tiles to drag onto lanes.
class MixerDock : public QWidget {
	Q_OBJECT

public:
	MixerDock(ChannelManager *mixer, QWidget *parent = nullptr);
	~MixerDock() override;

	// The latest atlas frame; previews paint their slice of it.
	const QImage &frame() const { return frame_; }

	int selectedChannel() const { return selected_; }
	void selectChannel(int channel);
	void loadIntoSelected(const std::string &uuid);

	// Library management, also used by the tiles.
	const std::string &selectedSource() const { return selectedSource_; }
	void selectLibrarySource(const std::string &uuid);
	void showLibraryMenu(const std::string &uuid, const QPoint &globalPos);

protected:
	void showEvent(QShowEvent *event) override;
	void hideEvent(QHideEvent *event) override;
	bool eventFilter(QObject *watched, QEvent *event) override;

private:
	void onStructureChanged();
	void rebuildLanes();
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

	ChannelManager *mixer_;
	std::unique_ptr<PreviewAtlas> atlas_;
	QImage frame_;
	uint64_t lastFrame_ = 0;
	QTimer *repaintTimer_;
	QTimer *hideTimer_;
	bool dockVisible_ = false;
	int selected_ = 1;

	QStackedWidget *pages_;
	QLabel *setupStatus_;
	QHBoxLayout *snapshotBar_;
	QHBoxLayout *lanesLayout_;
	std::vector<MixerLane *> lanes_;
	std::vector<int> laneOrder_;

	QVBoxLayout *masterRows_;
	std::vector<std::string> masterNames_;
	QSlider *masterFader_;
	QPushButton *blackout_;
	QLabel *statusLabel_;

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
