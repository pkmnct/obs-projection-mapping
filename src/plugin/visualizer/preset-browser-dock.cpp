#include "plugin/visualizer/preset-browser-dock.hpp"

#include "core/visualizer.hpp"
#include "plugin/module-paths.hpp"
#include "plugin/visualizer/preset-library.hpp"

#include <obs-module.h>

#include <QAbstractListModel>
#include <QApplication>
#include <QCache>
#include <QComboBox>
#include <QCursor>
#include <QDesktopServices>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QHBoxLayout>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScrollBar>
#include <QSet>
#include <QSignalBlocker>
#include <QSlider>
#include <QSortFilterProxyModel>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QThreadPool>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <atomic>
#include <map>
#include <memory>
#include <set>
#include <string_view>
#include <string>
#include <vector>

namespace pm::viz {

namespace {

constexpr const char *kSourceId = "pm_milkdrop_source";
constexpr const char *kLog = "[projection-mapping] preset browser:";
// The animated preview: OpenDrop VJ samples a frame every kPreviewStride
// rendered frames; at 60 fps that is 12 frames a second.
constexpr int kPreviewFrameMs = 1000 * cache::kPreviewStride / 60;

QString fromUtf8(const std::string &s)
{
	return QString::fromUtf8(s.data(), (qsizetype)s.size());
}

std::string toUtf8(const QString &s)
{
	return s.toUtf8().toStdString();
}

enum Role {
	PathRole = Qt::UserRole + 1,
	NameRole,
	DirRole,
	BlockedRole,
	StrikesRole,
	FavouriteRole,
	CurrentRole,
	WhyRole,
};

// --- Settings ----------------------------------------------------------------------

struct BrowserSettings {
	QSet<QString> favourites; // preset paths
	QString source;           // the controlled source's UUID
	int zoom = 160;           // thumbnail width
};

QString settingsPath()
{
	return moduleConfigPath("milkdrop-favourites.json");
}

BrowserSettings loadSettings()
{
	BrowserSettings settings;
	QFile file(settingsPath());
	if (!file.open(QIODevice::ReadOnly)) {
		return settings;
	}
	const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
	for (const QJsonValue &value : root.value("favourites").toArray()) {
		settings.favourites.insert(value.toString());
	}
	settings.source = root.value("source").toString();
	settings.zoom = std::clamp(root.value("zoom").toInt(160), 96, 384);
	return settings;
}

void saveSettings(const BrowserSettings &settings)
{
	const QString path = settingsPath();
	if (path.isEmpty()) {
		return;
	}
	QStringList favourites(settings.favourites.begin(), settings.favourites.end());
	favourites.sort();
	QDir().mkpath(QFileInfo(path).absolutePath());
	QSaveFile file(path);
	if (file.open(QIODevice::WriteOnly)) {
		const QJsonObject root{{"favourites", QJsonArray::fromStringList(favourites)},
				       {"source", settings.source},
				       {"zoom", settings.zoom}};
		file.write(QJsonDocument(root).toJson());
		file.commit();
	}
}

// --- Sources -----------------------------------------------------------------------

struct SourceRef {
	QString uuid;
	QString name;
	bool operator==(const SourceRef &other) const { return uuid == other.uuid && name == other.name; }
};

std::vector<SourceRef> milkdropSources()
{
	std::vector<SourceRef> sources;
	obs_enum_sources(
		[](void *param, obs_source_t *source) {
			if (std::string_view(obs_source_get_unversioned_id(source)) == kSourceId) {
				static_cast<std::vector<SourceRef> *>(param)->push_back(
					{QString::fromUtf8(obs_source_get_uuid(source)),
					 QString::fromUtf8(obs_source_get_name(source))});
			}
			return true;
		},
		&sources);
	std::sort(sources.begin(), sources.end(),
		  [](const SourceRef &a, const SourceRef &b) { return a.name.compare(b.name, Qt::CaseInsensitive) < 0; });
	return sources;
}

// Calls one of the source's procedures (see milkdrop-source.cpp). False
// when the source is gone.
template<typename Fill, typename Read>
bool callSource(const QString &uuid, const char *proc, Fill fill, Read read)
{
	if (uuid.isEmpty()) {
		return false;
	}
	obs_source_t *source = obs_get_source_by_uuid(uuid.toUtf8().constData());
	if (!source) {
		return false;
	}
	calldata_t cd;
	calldata_init(&cd);
	fill(&cd);
	const bool called = proc_handler_call(obs_source_get_proc_handler(source), proc, &cd);
	if (called) {
		read(&cd);
	}
	calldata_free(&cd);
	obs_source_release(source);
	return called;
}

void refreshEverySource()
{
	for (const SourceRef &source : milkdropSources()) {
		callSource(source.uuid, "refresh_blocked", [](calldata_t *) {}, [](calldata_t *) {});
	}
}

// --- Image files -----------------------------------------------------------------

// Thumbnails and preview strips are read off the UI thread, each on a pool
// of its own so a strip never waits behind a screenful of thumbnails.
QThreadPool *makePool(int threads)
{
	auto *pool = new QThreadPool(qApp);
	pool->setMaxThreadCount(threads);
	return pool;
}

QThreadPool *thumbnailLoader()
{
	static QThreadPool *pool = makePool(2);
	return pool;
}

QThreadPool *stripLoader()
{
	static QThreadPool *pool = makePool(1);
	return pool;
}

// `bytes` bytes from `file`, or empty when it is missing or another size.
QByteArray readExactly(const std::string &file, size_t bytes)
{
	QFile f(fromUtf8(file));
	if (file.empty() || f.size() != (qint64)bytes || !f.open(QIODevice::ReadOnly)) {
		return {};
	}
	QByteArray data = f.readAll();
	return (size_t)data.size() == bytes ? data : QByteArray();
}

// --- Model -------------------------------------------------------------------------

class PresetModel : public QAbstractListModel {
public:
	explicit PresetModel(QObject *parent) : QAbstractListModel(parent) { thumbs_.setMaxCost(800); }

	void setFolder(PresetFolder folder)
	{
		beginResetModel();
		*liveGeneration_ = ++generation_;
		folder_ = std::move(folder);
		thumbState_.assign(folder_.names.size(), Unknown);
		thumbs_.clear();
		paths_.clear();
		dirs_.clear();
		baseNames_.clear();
		rows_.clear();
		for (size_t i = 0; i < folder_.names.size(); ++i) {
			const QString name = fromUtf8(folder_.names[i]);
			const QString path = fromUtf8(folder_.paths[i]);
			const qsizetype cut = std::max(name.lastIndexOf('/'), name.lastIndexOf('\\'));
			paths_.push_back(path);
			dirs_.push_back(cut < 0 ? QString() : name.left(cut));
			baseNames_.push_back(cut < 0 ? name : name.mid(cut + 1));
			rows_.insert(path, (int)i);
		}
		endResetModel();
	}

	const PresetFolder &folder() const { return folder_; }
	const std::vector<QString> &dirs() const { return dirs_; }
	int rowOf(const QString &path) const { return rows_.value(path, -1); }

	void setStanding(std::map<std::string, PresetLibrary::Standing> standing)
	{
		if (standing.size() == standing_.size() &&
		    std::equal(standing.begin(), standing.end(), standing_.begin(), [](const auto &a, const auto &b) {
			    return a.first == b.first && a.second.blocked == b.second.blocked &&
				   a.second.strikes == b.second.strikes;
		    })) {
			return;
		}
		standing_ = std::move(standing);
		allChanged();
	}

	void setFavourites(const QSet<QString> *favourites) { favourites_ = favourites; }
	void favouritesChanged() { allChanged(); }

	void setCurrent(const QString &path)
	{
		if (path == current_) {
			return;
		}
		const int before = rowOf(current_);
		current_ = path;
		for (int row : {before, rowOf(current_)}) {
			if (row >= 0) {
				emit dataChanged(index(row), index(row));
			}
		}
	}

	// Thumbnails are read when first shown; looked up again after this.
	void forgetImages()
	{
		*liveGeneration_ = ++generation_;
		std::fill(thumbState_.begin(), thumbState_.end(), Unknown);
		thumbs_.clear();
		allChanged();
	}

	int generation() const { return generation_; }

	// The thumbnail, or null while it loads (on thumbnailLoader) or when there
	// is none (thumbnailMissing).
	const QImage *thumbnail(int row) const
	{
		if (row < 0 || row >= (int)thumbState_.size()) {
			return nullptr;
		}
		if (const QImage *image = thumbs_.object(row)) {
			return image;
		}
		const ThumbState state = thumbState_[(size_t)row];
		if (state == Unknown || state == Found) { // Found: evicted from the cache
			thumbState_[(size_t)row] = Loading;
			QPointer<PresetModel> self(const_cast<PresetModel *>(this));
			const int generation = generation_;
			const std::shared_ptr<std::atomic<int>> live = liveGeneration_;
			const std::string root = folder_.root, name = folder_.names[(size_t)row];
			thumbnailLoader()->start([self, generation, live, row, root, name] {
				if (live->load() != generation) {
					return; // the folder or the images were reset since
				}
				const QByteArray bytes = readExactly(PresetLibrary::instance().thumbnailFile(root, name),
								     cache::kThumbBytes);
				QMetaObject::invokeMethod(
					qApp,
					[self, generation, row, bytes] {
						if (self && generation == self->generation_) {
							self->thumbnailRead(row, bytes);
						}
					},
					Qt::QueuedConnection);
			});
		}
		return nullptr;
	}

	bool thumbnailMissing(int row) const
	{
		return row >= 0 && row < (int)thumbState_.size() && thumbState_[(size_t)row] == Missing;
	}

	// The preset's name relative to the folder, for cache lookups.
	std::string cacheName(int row) const
	{
		return row >= 0 && row < (int)folder_.names.size() ? folder_.names[(size_t)row] : std::string();
	}

	int rowCount(const QModelIndex &parent = {}) const override
	{
		return parent.isValid() ? 0 : (int)folder_.names.size();
	}

	QVariant data(const QModelIndex &index, int role) const override
	{
		if (!index.isValid() || index.row() >= (int)paths_.size()) {
			return {};
		}
		const size_t row = (size_t)index.row();
		const auto standing = standing_.find(folder_.paths[row]);
		switch (role) {
		case Qt::DisplayRole:
			return baseNames_[row];
		case NameRole:
			return fromUtf8(folder_.names[row]);
		case PathRole:
			return paths_[row];
		case DirRole:
			return dirs_[row];
		case BlockedRole:
			return standing != standing_.end() && standing->second.blocked;
		case StrikesRole:
			return standing != standing_.end() ? standing->second.strikes : 0;
		case FavouriteRole:
			return favourites_ && favourites_->contains(paths_[row]);
		case CurrentRole:
			return paths_[row] == current_;
		case WhyRole:
			return standing != standing_.end() ? fromUtf8(standing->second.why) : QString();
		case Qt::ToolTipRole: {
			QString tip = QDir::toNativeSeparators(fromUtf8(folder_.names[row]));
			if (standing != standing_.end()) {
				const QString why = fromUtf8(standing->second.why).toHtmlEscaped();
				tip = tip.toHtmlEscaped() +
				      (standing->second.blocked
					       ? QString("<br><b>Blocked:</b> %1<br>Right-click to unblock it.").arg(why)
					       : QString("<br><b>%1 crash:</b> %2<br>Blocked after %3.")
							 .arg(QString::number(standing->second.strikes), why,
							      QString::number(PresetLibrary::kStrikes)));
			}
			return tip;
		}
		default:
			return {};
		}
	}

private:
	void thumbnailRead(int row, const QByteArray &bytes)
	{
		if (bytes.isEmpty()) {
			thumbState_[(size_t)row] = Missing;
		} else {
			auto *image = new QImage(cache::kThumbWidth, cache::kThumbHeight, QImage::Format_RGBA8888);
			std::copy(bytes.constBegin(), bytes.constEnd(), reinterpret_cast<char *>(image->bits()));
			thumbState_[(size_t)row] = Found;
			thumbs_.insert(row, image);
		}
		emit dataChanged(index(row), index(row));
	}

	void allChanged()
	{
		if (!paths_.empty()) {
			emit dataChanged(index(0), index((int)paths_.size() - 1));
		}
	}

	enum ThumbState : uint8_t { Unknown, Loading, Found, Missing };
	int generation_ = 0; // bumped when the folder or the images are reset
	// generation_, readable by loader threads: they skip reads gone stale.
	std::shared_ptr<std::atomic<int>> liveGeneration_ = std::make_shared<std::atomic<int>>(0);

	PresetFolder folder_;
	std::vector<QString> paths_, dirs_, baseNames_;
	QHash<QString, int> rows_;
	mutable std::vector<ThumbState> thumbState_;
	mutable QCache<int, QImage> thumbs_;
	std::map<std::string, PresetLibrary::Standing> standing_;
	const QSet<QString> *favourites_ = nullptr;
	QString current_;
};

// --- Filter ------------------------------------------------------------------------

class PresetFilter : public QSortFilterProxyModel {
public:
	using QSortFilterProxyModel::QSortFilterProxyModel;

	void set(const QString &text, const QString &dir, bool favouritesOnly, bool hideBlocked)
	{
		words_ = text.split(' ', Qt::SkipEmptyParts);
		dir_ = dir;
		favouritesOnly_ = favouritesOnly;
		hideBlocked_ = hideBlocked;
		invalidateRowsFilter();
	}

protected:
	bool filterAcceptsRow(int row, const QModelIndex &parent) const override
	{
		const QModelIndex index = sourceModel()->index(row, 0, parent);
		if (favouritesOnly_ && !index.data(FavouriteRole).toBool()) {
			return false;
		}
		if (hideBlocked_ && index.data(BlockedRole).toBool()) {
			return false;
		}
		if (!dir_.isNull()) {
			const QString dir = index.data(DirRole).toString();
			if (dir != dir_ && !(dir.startsWith(dir_) && dir.size() > dir_.size() &&
					      (dir[dir_.size()] == '/' || dir[dir_.size()] == '\\'))) {
				return false;
			}
		}
		if (!words_.isEmpty()) {
			const QString name = index.data(NameRole).toString();
			for (const QString &word : words_) {
				if (!name.contains(word, Qt::CaseInsensitive)) {
					return false;
				}
			}
		}
		return true;
	}

private:
	QStringList words_;
	QString dir_; // null: every folder
	bool favouritesOnly_ = false;
	bool hideBlocked_ = false;
};

// --- Delegate ----------------------------------------------------------------------

struct Hover {
	int row = -1;       // source row
	QByteArray strip;   // its preview, kPreviewBytes, or empty (none, or loading)
	int frame = 0;
	int token = 0;      // bumped on every change, to drop stale strip reads
	// token, readable by the loader thread: a strip read gone stale is skipped.
	std::shared_ptr<std::atomic<int>> liveToken = std::make_shared<std::atomic<int>>(0);
};

class PresetDelegate : public QStyledItemDelegate {
public:
	PresetDelegate(const PresetModel *model, const Hover *hover, QObject *parent)
		: QStyledItemDelegate(parent), model_(model), hover_(hover)
	{
	}

	void setWidth(int width) { width_ = width; }

	QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &) const override
	{
		return {width_ + 6, width_ * 9 / 16 + option.fontMetrics.height() + 10};
	}

	void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
	{
		painter->save();
		painter->setRenderHint(QPainter::SmoothPixmapTransform);
		const QRect cell = option.rect.adjusted(3, 3, -3, -3);
		const QRect thumb(cell.left(), cell.top(), cell.width(), cell.width() * 9 / 16);
		const int row = index.data(PathRole).isValid() ? model_->rowOf(index.data(PathRole).toString()) : -1;
		const bool blocked = index.data(BlockedRole).toBool();

		if (row >= 0 && row == hover_->row && !hover_->strip.isEmpty()) {
			const size_t frameBytes = cache::kPreviewBytes / cache::kPreviewFrames;
			const QImage frame(reinterpret_cast<const uchar *>(hover_->strip.constData()) +
						   frameBytes * (size_t)hover_->frame,
					   cache::kPreviewWidth, cache::kPreviewHeight, QImage::Format_RGBA8888);
			painter->drawImage(thumb, frame);
		} else if (const QImage *image = model_->thumbnail(row)) {
			painter->drawImage(thumb, *image);
		} else {
			painter->fillRect(thumb, QColor(40, 40, 44));
			if (model_->thumbnailMissing(row)) {
				painter->setPen(QColor(130, 130, 140));
				painter->drawText(thumb, Qt::AlignCenter, "no preview");
			}
		}

		if (blocked) {
			painter->fillRect(thumb, QColor(110, 0, 0, 170));
			QFont bold = option.font;
			bold.setBold(true);
			painter->setFont(bold);
			painter->setPen(Qt::white);
			painter->drawText(thumb, Qt::AlignCenter, "BLOCKED");
			painter->setFont(option.font);
		} else if (const int strikes = index.data(StrikesRole).toInt()) {
			const QString text = strikes == 1 ? "1 crash" : QString("%1 crashes").arg(strikes);
			const QRect badge(thumb.left() + 3, thumb.top() + 3, option.fontMetrics.horizontalAdvance(text) + 8,
					  option.fontMetrics.height() + 2);
			painter->fillRect(badge, QColor(200, 120, 0, 220));
			painter->setPen(Qt::black);
			painter->drawText(badge, Qt::AlignCenter, text);
		}
		if (index.data(FavouriteRole).toBool()) {
			QFont star = option.font;
			star.setPointSizeF(star.pointSizeF() * 1.4);
			painter->setFont(star);
			painter->setPen(QColor(255, 210, 40));
			painter->drawText(thumb.adjusted(0, 1, -4, 0), Qt::AlignTop | Qt::AlignRight, QString(QChar(0x2605)));
			painter->setFont(option.font);
		}

		const bool current = index.data(CurrentRole).toBool();
		const bool selected = option.state & QStyle::State_Selected;
		if (current || selected) {
			painter->setPen(QPen(current ? QColor(60, 220, 90) : option.palette.highlight().color(), 3));
			painter->drawRect(thumb.adjusted(1, 1, -2, -2));
		}

		const QRect text(cell.left(), thumb.bottom() + 3, cell.width(), option.fontMetrics.height());
		painter->setPen(blocked ? option.palette.color(QPalette::Disabled, QPalette::Text)
					: option.palette.color(QPalette::Text));
		if (current) {
			QFont bold = option.font;
			bold.setBold(true);
			painter->setFont(bold);
		}
		painter->drawText(text, Qt::AlignHCenter | Qt::AlignVCenter,
				  painter->fontMetrics().elidedText(index.data().toString(), Qt::ElideMiddle,
								    text.width()));
		painter->restore();
	}

private:
	const PresetModel *model_;
	const Hover *hover_;
	int width_ = 160;
};

// --- Dock --------------------------------------------------------------------------

class PresetBrowser : public QWidget {
public:
	explicit PresetBrowser(QWidget *parent);
	void shutdown()
	{
		poll_.stop();
		hoverTimer_.stop();
		if (saveTimer_.isActive()) {
			saveTimer_.stop();
			saveSettings(settings_);
		}
		stopped_ = true;
	}

protected:
	bool eventFilter(QObject *watched, QEvent *event) override;

private:
	void pollSources();
	void scan(const QString &root);
	void rebuildDirs();
	void applyFilter();
	void setHover(int row);
	void hoverUnderCursor();
	int sourceRow(const QModelIndex &proxyIndex) const;
	QString pathAt(const QModelIndex &proxyIndex) const;
	void setFolder(PresetFolder folder);
	void play(const QString &path);
	void unblock(const QString &path);
	void toggleFavourite(const QString &path);
	void showMenu(const QPoint &pos);
	void stepSource(int direction);

	BrowserSettings settings_;
	PresetModel *model_;
	PresetFilter *filter_;
	PresetDelegate *delegate_;
	QListView *view_;
	QComboBox *sources_;
	QComboBox *dirs_;
	QLineEdit *search_;
	QToolButton *favouritesOnly_;
	QToolButton *hideBlocked_;
	QLabel *status_;
	QTimer poll_;
	QTimer hoverTimer_;
	QTimer saveTimer_; // settings changed by the size slider, saved when it rests
	Hover hover_;
	std::vector<SourceRef> sourceList_;
	QString folderRoot_;   // the folder shown (or being scanned)
	QString currentPath_;  // the controlled source's preset
	int scanGeneration_ = 0;
	QString wantedDir_; // the subfolder the user picked, kept across rescans
	bool scanning_ = false;
	bool sourceShowing_ = true;
	bool stopped_ = false;
};

QPointer<PresetBrowser> browser;

PresetBrowser::PresetBrowser(QWidget *parent) : QWidget(parent), settings_(loadSettings())
{
	setObjectName("pmMilkdropPresetBrowser");
	model_ = new PresetModel(this);
	model_->setFavourites(&settings_.favourites);
	filter_ = new PresetFilter(this);
	filter_->setSourceModel(model_);

	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(4, 4, 4, 4);
	layout->setSpacing(4);

	auto *top = new QHBoxLayout();
	sources_ = new QComboBox(this);
	sources_->setToolTip("The MilkDrop source the browser controls");
	sources_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
	sources_->setMinimumContentsLength(8);
	auto *previous = new QToolButton(this);
	previous->setIcon(style()->standardIcon(QStyle::SP_MediaSkipBackward));
	previous->setToolTip("Previous preset");
	auto *next = new QToolButton(this);
	next->setIcon(style()->standardIcon(QStyle::SP_MediaSkipForward));
	next->setToolTip("Next preset");
	top->addWidget(sources_, 1);
	top->addWidget(previous);
	top->addWidget(next);
	layout->addLayout(top);

	auto *filters = new QHBoxLayout();
	search_ = new QLineEdit(this);
	search_->setPlaceholderText("Search presets");
	search_->setClearButtonEnabled(true);
	dirs_ = new QComboBox(this);
	dirs_->setToolTip("Subfolder");
	dirs_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
	dirs_->setMinimumContentsLength(8);
	favouritesOnly_ = new QToolButton(this);
	favouritesOnly_->setText(QString(QChar(0x2605)));
	favouritesOnly_->setToolTip("Favourites only");
	favouritesOnly_->setCheckable(true);
	hideBlocked_ = new QToolButton(this);
	hideBlocked_->setIcon(style()->standardIcon(QStyle::SP_DialogCancelButton));
	hideBlocked_->setToolTip("Hide blocked presets");
	hideBlocked_->setCheckable(true);
	filters->addWidget(search_, 2);
	filters->addWidget(dirs_, 1);
	filters->addWidget(favouritesOnly_);
	filters->addWidget(hideBlocked_);
	layout->addLayout(filters);

	view_ = new QListView(this);
	view_->setModel(filter_);
	view_->setViewMode(QListView::IconMode);
	view_->setResizeMode(QListView::Adjust);
	view_->setMovement(QListView::Static);
	view_->setUniformItemSizes(true);
	view_->setWrapping(true);
	view_->setSelectionMode(QAbstractItemView::SingleSelection);
	view_->setMouseTracking(true);
	view_->setContextMenuPolicy(Qt::CustomContextMenu);
	view_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
	delegate_ = new PresetDelegate(model_, &hover_, this);
	delegate_->setWidth(settings_.zoom);
	view_->setItemDelegate(delegate_);
	view_->viewport()->installEventFilter(this);
	view_->installEventFilter(this);
	layout->addWidget(view_, 1);

	auto *bottom = new QHBoxLayout();
	status_ = new QLabel(this);
	status_->setTextInteractionFlags(Qt::NoTextInteraction);
	auto *zoom = new QSlider(Qt::Horizontal, this);
	zoom->setRange(96, 384);
	zoom->setValue(settings_.zoom);
	zoom->setToolTip("Thumbnail size");
	zoom->setMaximumWidth(100);
	auto *reload = new QToolButton(this);
	reload->setIcon(style()->standardIcon(QStyle::SP_BrowserReload));
	reload->setToolTip("Rescan the folder and reload thumbnails");
	bottom->addWidget(status_, 1);
	bottom->addWidget(zoom);
	bottom->addWidget(reload);
	layout->addLayout(bottom);

	connect(search_, &QLineEdit::textChanged, this, [this] { applyFilter(); });
	connect(dirs_, &QComboBox::currentIndexChanged, this, [this] {
		wantedDir_ = dirs_->currentData().toString(); // only the user's picks: rebuilds block signals
		applyFilter();
	});
	connect(favouritesOnly_, &QToolButton::toggled, this, [this] { applyFilter(); });
	connect(hideBlocked_, &QToolButton::toggled, this, [this] { applyFilter(); });
	connect(sources_, &QComboBox::activated, this, [this] {
		settings_.source = sources_->currentData().toString();
		saveSettings(settings_);
		pollSources();
	});
	connect(previous, &QToolButton::clicked, this, [this] { stepSource(-1); });
	connect(next, &QToolButton::clicked, this, [this] { stepSource(1); });
	connect(view_, &QListView::activated, this, [this](const QModelIndex &index) { play(pathAt(index)); });
	connect(view_, &QListView::customContextMenuRequested, this, [this](const QPoint &pos) { showMenu(pos); });
	connect(zoom, &QSlider::valueChanged, this, [this](int value) {
		settings_.zoom = value;
		delegate_->setWidth(value);
		// Uniform item sizes are measured once: make the view ask again.
		view_->setUniformItemSizes(false);
		view_->setUniformItemSizes(true);
		view_->doItemsLayout();
		saveTimer_.start();
	});
	saveTimer_.setSingleShot(true);
	saveTimer_.setInterval(1000);
	connect(&saveTimer_, &QTimer::timeout, this, [this] { saveSettings(settings_); });
	// Scrolling moves tiles under a still cursor.
	connect(view_->verticalScrollBar(), &QScrollBar::valueChanged, this, [this] { hoverUnderCursor(); });
	connect(reload, &QToolButton::clicked, this, [this] {
		const QString root = folderRoot_;
		model_->forgetImages();
		if (!root.isEmpty()) {
			scan(root);
		}
	});

	hoverTimer_.setInterval(kPreviewFrameMs);
	connect(&hoverTimer_, &QTimer::timeout, this, [this] {
		if (hover_.row < 0 || hover_.strip.isEmpty()) {
			return;
		}
		hover_.frame = (hover_.frame + 1) % cache::kPreviewFrames;
		const QModelIndex index = filter_->mapFromSource(model_->index(hover_.row));
		if (index.isValid()) {
			view_->viewport()->update(view_->visualRect(index));
		}
	});
	poll_.setInterval(500);
	connect(&poll_, &QTimer::timeout, this, [this] { pollSources(); });
	poll_.start();
	applyFilter();
	QTimer::singleShot(0, this, [this] { pollSources(); });
}

int PresetBrowser::sourceRow(const QModelIndex &proxyIndex) const
{
	const QModelIndex index = filter_->mapToSource(proxyIndex);
	return index.isValid() ? index.row() : -1;
}

QString PresetBrowser::pathAt(const QModelIndex &proxyIndex) const
{
	return proxyIndex.isValid() ? proxyIndex.data(PathRole).toString() : QString();
}

void PresetBrowser::setFolder(PresetFolder folder)
{
	setHover(-1);
	model_->setFolder(std::move(folder));
	model_->setCurrent(QString());
	model_->setCurrent(currentPath_);
	rebuildDirs();
	applyFilter();
}

void PresetBrowser::pollSources()
{
	if (stopped_) {
		return;
	}
	// The list of MilkDrop sources, kept in step with OBS.
	std::vector<SourceRef> sources = milkdropSources();
	if (sources != sourceList_) {
		sourceList_ = std::move(sources);
		const QSignalBlocker block(sources_);
		sources_->clear();
		for (const SourceRef &source : sourceList_) {
			sources_->addItem(source.name, source.uuid);
		}
		if (sourceList_.empty()) {
			sources_->addItem("No MilkDrop source", QString());
		}
	}
	int selected = sources_->findData(settings_.source);
	if (selected < 0 && !sourceList_.empty()) {
		selected = 0; // the saved one is gone: the first, without saving it
	}
	if (selected >= 0 && sources_->currentIndex() != selected) {
		const QSignalBlocker block(sources_);
		sources_->setCurrentIndex(selected);
	}
	const QString uuid = sources_->currentData().toString();

	QString path, folder;
	bool showing = true;
	callSource(uuid, "current_preset", [](calldata_t *) {},
		   [&](calldata_t *cd) {
			   path = QString::fromUtf8(calldata_string(cd, "path"));
			   folder = QString::fromUtf8(calldata_string(cd, "folder"));
			   showing = calldata_bool(cd, "showing");
		   });
	sourceShowing_ = showing;
	// The grid only ever shows the folder the chosen source plays from:
	// presets from another folder would be ignored by it.
	if (folder != folderRoot_) {
		folderRoot_ = folder;
		++scanGeneration_; // a scan still running is for another folder
		scanning_ = false;
		setFolder({});
		if (!folder.isEmpty()) {
			scan(folder);
		}
	}
	currentPath_ = path;
	model_->setCurrent(path);
	model_->setStanding(PresetLibrary::instance().troubled());

	if (uuid.isEmpty()) {
		status_->setText("Add a MilkDrop Visualizer source to browse its presets.");
		status_->setToolTip(QString());
	} else if (folderRoot_.isEmpty()) {
		status_->setText("The source has no preset folder, or it has no presets.");
		status_->setToolTip(QString());
	} else if (scanning_) {
		status_->setText("Scanning " + QDir::toNativeSeparators(folderRoot_) + QString(QChar(0x2026)));
		status_->setToolTip(QString());
	} else if (model_->rowCount() == 0) {
		status_->setText("No presets in " + QDir::toNativeSeparators(folderRoot_));
		status_->setToolTip(QString());
	} else {
		const int row = model_->rowOf(path);
		const QString now = row >= 0 ? model_->index(row).data().toString() : QString("-");
		status_->setText(QString("%1 of %2 %3 %4: %5")
					 .arg(QString::number(filter_->rowCount()), QString::number(model_->rowCount()),
					      QString(QChar(0x00B7)),
					      showing ? QString("now") : QString("cued (source hidden)"), now));
		status_->setToolTip(row >= 0 ? QDir::toNativeSeparators(model_->index(row).data(NameRole).toString())
					     : QString());
	}
}

// A big folder takes a while: scanned on a worker thread.
void PresetBrowser::scan(const QString &root)
{
	scanning_ = true;
	const int generation = ++scanGeneration_;
	QPointer<PresetBrowser> self(this);
	QThreadPool::globalInstance()->start([self, root, generation] {
		auto folder = std::make_shared<PresetFolder>(PresetLibrary::scanFolder(toUtf8(root)));
		QMetaObject::invokeMethod(
			qApp,
			[self, folder, generation] {
				if (!self || self->stopped_ || generation != self->scanGeneration_) {
					return;
				}
				self->scanning_ = false;
				self->setFolder(std::move(*folder));
				blog(LOG_INFO, "%s %d presets in '%s'", kLog, self->model_->rowCount(),
				     self->model_->folder().root.c_str());
			},
			Qt::QueuedConnection);
	});
}

void PresetBrowser::rebuildDirs()
{
	const QString &selected = wantedDir_;
	std::set<QString> all;
	for (const QString &dir : model_->dirs()) {
		// Every level, so a parent folder can be picked too.
		for (qsizetype at = 0; at >= 0 && !dir.isEmpty();) {
			at = dir.indexOf(QRegularExpression("[/\\\\]"), at + 1);
			all.insert(at < 0 ? dir : dir.left(at));
		}
	}
	const QSignalBlocker block(dirs_);
	dirs_->clear();
	dirs_->addItem("All folders", QString());
	for (const QString &dir : all) {
		const int depth = (int)dir.count(QRegularExpression("[/\\\\]"));
		const qsizetype cut = std::max(dir.lastIndexOf('/'), dir.lastIndexOf('\\'));
		dirs_->addItem(QString(depth * 2, ' ') + (cut < 0 ? dir : dir.mid(cut + 1)), dir);
		dirs_->setItemData(dirs_->count() - 1, QDir::toNativeSeparators(dir), Qt::ToolTipRole);
	}
	const int index = dirs_->findData(selected);
	dirs_->setCurrentIndex(index < 0 ? 0 : index);
}

void PresetBrowser::applyFilter()
{
	const QString dir = dirs_->currentIndex() > 0 ? dirs_->currentData().toString() : QString();
	filter_->set(search_->text(), dir, favouritesOnly_->isChecked(), hideBlocked_->isChecked());
}

void PresetBrowser::setHover(int row)
{
	if (row == hover_.row) {
		return;
	}
	const int before = hover_.row;
	hover_.row = row;
	hover_.frame = 0;
	hover_.strip.clear();
	hoverTimer_.stop();
	const int token = ++hover_.token;
	*hover_.liveToken = token;
	stripLoader()->clear(); // reads for tiles the cursor already left
	if (row >= 0) {
		// Read off the UI thread: sweeping the cursor over the grid would
		// otherwise read 1.7 MB per tile on it.
		QPointer<PresetBrowser> self(this);
		const std::shared_ptr<std::atomic<int>> live = hover_.liveToken;
		const std::string root = model_->folder().root, name = model_->cacheName(row);
		stripLoader()->start([self, token, live, root, name] {
			if (live->load() != token) {
				return;
			}
			const QByteArray strip =
				readExactly(PresetLibrary::instance().previewFile(root, name), cache::kPreviewBytes);
			if (strip.isEmpty()) {
				return;
			}
			QMetaObject::invokeMethod(
				qApp,
				[self, token, strip] {
					if (!self || self->stopped_ || token != self->hover_.token) {
						return;
					}
					self->hover_.strip = strip;
					self->hoverTimer_.start();
				},
				Qt::QueuedConnection);
		});
	}
	for (int r : {before, row}) {
		const QModelIndex index = r >= 0 ? filter_->mapFromSource(model_->index(r)) : QModelIndex();
		if (index.isValid()) {
			view_->viewport()->update(view_->visualRect(index));
		}
	}
}

void PresetBrowser::hoverUnderCursor()
{
	const QPoint pos = view_->viewport()->mapFromGlobal(QCursor::pos());
	setHover(view_->viewport()->rect().contains(pos) ? sourceRow(view_->indexAt(pos)) : -1);
}

bool PresetBrowser::eventFilter(QObject *watched, QEvent *event)
{
	if (watched == view_->viewport()) {
		if (event->type() == QEvent::MouseMove) {
			const auto *move = static_cast<QMouseEvent *>(event);
			setHover(sourceRow(view_->indexAt(move->position().toPoint())));
		} else if (event->type() == QEvent::Leave) {
			setHover(-1);
		}
	} else if (watched == view_ && event->type() == QEvent::KeyPress) {
		const auto *key = static_cast<QKeyEvent *>(event);
		if (key->key() == Qt::Key_F && key->modifiers() == Qt::NoModifier) {
			toggleFavourite(pathAt(view_->currentIndex()));
			return true;
		}
	}
	return QWidget::eventFilter(watched, event);
}

void PresetBrowser::play(const QString &path)
{
	const int row = model_->rowOf(path);
	if (row < 0) {
		return;
	}
	const QModelIndex index = model_->index(row);
	if (index.data(BlockedRole).toBool()) {
		const auto answer = QMessageBox::question(
			this, "Blocked preset",
			QString("\"%1\" is blocked because it crashed, hung or failed:\n\n%2\n\nUnblock it and play it?")
				.arg(index.data().toString(), index.data(WhyRole).toString()));
		if (answer != QMessageBox::Yes) {
			return;
		}
		PresetLibrary::instance().unblock(toUtf8(path));
		refreshEverySource();
	}
	const QString uuid = sources_->currentData().toString();
	const bool sent = callSource(
		uuid, "load_preset",
		[&](calldata_t *cd) { calldata_set_string(cd, "path", path.toUtf8().constData()); },
		[](calldata_t *) {});
	if (!sent) {
		status_->setText("No MilkDrop source to play it on.");
	} else if (!sourceShowing_) {
		status_->setText("Cued: the source is hidden, and plays it when shown.");
	}
}

void PresetBrowser::stepSource(int direction)
{
	callSource(
		sources_->currentData().toString(), "step",
		[direction](calldata_t *cd) { calldata_set_int(cd, "direction", direction); }, [](calldata_t *) {});
}

void PresetBrowser::unblock(const QString &path)
{
	if (path.isEmpty()) {
		return;
	}
	PresetLibrary::instance().unblock(toUtf8(path));
	refreshEverySource();
	model_->setStanding(PresetLibrary::instance().troubled());
}

void PresetBrowser::toggleFavourite(const QString &path)
{
	if (path.isEmpty()) {
		return;
	}
	if (!settings_.favourites.remove(path)) {
		settings_.favourites.insert(path);
	}
	saveSettings(settings_);
	model_->favouritesChanged();
	if (favouritesOnly_->isChecked()) {
		applyFilter();
	}
}

void PresetBrowser::showMenu(const QPoint &pos)
{
	// By path, not row: the grid can be rescanned while the menu is open.
	const QModelIndex index = view_->indexAt(pos);
	const QString path = pathAt(index);
	if (path.isEmpty()) {
		return;
	}
	QMenu menu(this);
	menu.addAction("Play", this, [this, path] { play(path); });
	menu.addAction(index.data(FavouriteRole).toBool() ? "Remove from favourites" : "Add to favourites", this,
		       [this, path] { toggleFavourite(path); });
	if (index.data(BlockedRole).toBool() || index.data(StrikesRole).toInt() > 0) {
		menu.addAction(index.data(BlockedRole).toBool() ? "Unblock" : "Forget its crash", this,
			       [this, path] { unblock(path); });
	}
	menu.addSeparator();
	menu.addAction("Open its folder", this, [path] {
		QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
	});
	menu.exec(view_->viewport()->mapToGlobal(pos));
}

} // namespace

QWidget *createPresetBrowserDock(QWidget *parent)
{
	auto *dock = new PresetBrowser(parent);
	browser = dock;
	return dock;
}

void shutdownPresetBrowser()
{
	if (browser) {
		browser->shutdown();
	}
}

} // namespace pm::viz
