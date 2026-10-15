#include "plugin/surface-editor.hpp"
#include "plugin/canvas-snapshot.hpp"
#include "plugin/mapping-controller.hpp"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QTimer>

#include <algorithm>
#include <cmath>

namespace pm {

namespace {

constexpr double kHandleSize = 9.0;
constexpr double kSnapPixels = 8.0;
constexpr double kMinSlicePixels = 8.0;

QColor rgb(uint32_t c, int alpha = 255)
{
	return QColor((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF, alpha);
}

// Best offset that moves any of `edges` onto any of `targets`, if within
// `threshold`; 0 otherwise.
double snapOffset(const std::vector<double> &edges, const std::vector<double> &targets, double threshold)
{
	double best = 0.0, bestDistance = threshold;
	for (double e : edges) {
		for (double t : targets) {
			double d = std::abs(t - e);
			if (d < bestDistance) {
				bestDistance = d;
				best = t - e;
			}
		}
	}
	return best;
}

Quad offsetQuad(Quad q, double dx, double dy)
{
	for (Vec2 &p : q) {
		p.x += dx;
		p.y += dy;
	}
	return q;
}

} // namespace

SurfaceEditor::SurfaceEditor(MappingController *controller, QWidget *parent)
	: QWidget(parent),
	  controller_(controller),
	  snapshot_(std::make_unique<CanvasSnapshot>()),
	  refreshTimer_(new QTimer(this))
{
	setMouseTracking(true);
	setFocusPolicy(Qt::ClickFocus);
	setMinimumHeight(160);
	setToolTip("Drag a box to choose the part of the canvas each display shows.\n"
		   "Drag corners to resize (Shift: free aspect). Hold Alt to disable snapping.\n"
		   "Arrow keys nudge by 1 px (Shift: 10 px).");

	refreshTimer_->setInterval(100);
	connect(refreshTimer_, &QTimer::timeout, this, qOverload<>(&QWidget::update));
	connect(controller_, &MappingController::layoutChanged, this, qOverload<>(&QWidget::update));
	connect(controller_, &MappingController::sliceEdited, this, qOverload<>(&QWidget::update));
	// A layout replaced mid-drag (e.g. a scene collection switch) ends the
	// drag; otherwise later mouse moves would each become an undo step.
	connect(controller_, &MappingController::layoutChanged, this, [this] {
		if (drag_ != Drag::None) {
			finishDrag();
		}
	});
	connect(controller_, &MappingController::monitorsChanged, this, qOverload<>(&QWidget::update));
	connect(controller_, &MappingController::shuttingDown, this, [this] {
		refreshTimer_->stop();
		snapshot_.reset();
	});
}

SurfaceEditor::~SurfaceEditor() = default;

void SurfaceEditor::setSelection(const std::string &outputId, int slice)
{
	if (selectedOutput_ == outputId && selectedSlice_ == slice) {
		return;
	}
	selectedOutput_ = outputId;
	selectedSlice_ = slice;
	update();
}

void SurfaceEditor::showEvent(QShowEvent *event)
{
	QWidget::showEvent(event);
	if (snapshot_) {
		snapshot_->setActive(true);
		refreshTimer_->start();
	}
}

void SurfaceEditor::hideEvent(QHideEvent *event)
{
	finishDrag();
	QWidget::hideEvent(event);
	if (snapshot_) {
		snapshot_->setActive(false);
	}
	refreshTimer_->stop();
}

std::vector<SurfaceEditor::Item> SurfaceEditor::items() const
{
	std::vector<Item> result;
	const Layout &layout = controller_->layout();
	const QSize canvas = canvasPixels();
	for (const Output &o : layout.outputs) {
		if (o.kind != OutputKind::Projection) {
			continue;
		}
		const MonitorInfo *monitor = findMonitor(controller_->monitors(), o.monitor);
		for (int i = 0; i < (int)o.slices.size(); ++i) {
			const Slice &s = o.slices[i];
			Item item;
			item.outputId = o.id;
			item.slice = i;
			item.input = s.input;
			item.color = outputColor(projectionIndex(layout, o.id));
			item.missing = !monitor;
			item.enabled = o.enabled && s.enabled;
			item.title = QString::fromStdString(o.name);
			if (o.slices.size() > 1) {
				item.title += " / " + QString::fromStdString(s.name);
			}
			auto b = quadBounds(s.input);
			item.detail = QString("%1 x %2 px").arg(std::lround(b[2] * canvas.width())).arg(std::lround(b[3] * canvas.height()));
			if (!monitor) {
				item.detail += "\nmonitor missing";
			} else {
				item.detail += "\n" + monitor->label();
			}
			result.push_back(item);
		}
	}
	return result;
}

QSize SurfaceEditor::canvasPixels() const
{
	return controller_->canvasSize();
}

QRectF SurfaceEditor::canvasRect() const
{
	QRectF area = QRectF(rect()).adjusted(10, 10, -10, -10);
	QSize canvas = canvasPixels();
	Quad fit = fitQuad(canvas.width(), canvas.height(), area.width(), area.height());
	return QRectF(area.left() + fit[0].x, area.top() + fit[0].y, fit[2].x - fit[0].x, fit[2].y - fit[0].y);
}

QPointF SurfaceEditor::toWidget(Vec2 p) const
{
	QRectF c = canvasRect();
	return QPointF(c.left() + p.x * c.width(), c.top() + p.y * c.height());
}

Vec2 SurfaceEditor::toSurface(QPointF p) const
{
	QRectF c = canvasRect();
	return {(p.x() - c.left()) / std::max(1.0, c.width()), (p.y() - c.top()) / std::max(1.0, c.height())};
}

const Slice *SurfaceEditor::selectedSlice() const
{
	const Output *o = controller_->layout().find(selectedOutput_);
	if (!o || o->kind != OutputKind::Projection || selectedSlice_ < 0 || selectedSlice_ >= (int)o->slices.size()) {
		return nullptr;
	}
	return &o->slices[selectedSlice_];
}

QRectF SurfaceEditor::selectedBoundsWidget() const
{
	const Slice *s = selectedSlice();
	if (!s) {
		return {};
	}
	auto b = quadBounds(s->input);
	return QRectF(toWidget({b[0], b[1]}), toWidget({b[0] + b[2], b[1] + b[3]}));
}

int SurfaceEditor::handleAt(QPointF pos) const
{
	QRectF r = selectedBoundsWidget();
	if (r.isNull()) {
		return -1;
	}
	const QPointF corners[4] = {r.topLeft(), r.topRight(), r.bottomRight(), r.bottomLeft()};
	for (int i = 0; i < 4; ++i) {
		if (std::abs(pos.x() - corners[i].x()) <= kHandleSize && std::abs(pos.y() - corners[i].y()) <= kHandleSize) {
			return i;
		}
	}
	return -1;
}

std::optional<std::pair<std::string, int>> SurfaceEditor::itemAt(QPointF pos) const
{
	// Prefer the selected slice, then the topmost (last drawn).
	std::optional<std::pair<std::string, int>> hit;
	for (const Item &item : items()) {
		QPolygonF poly;
		for (const Vec2 &p : item.input) {
			poly << toWidget(p);
		}
		if (!poly.containsPoint(pos, Qt::OddEvenFill)) {
			continue;
		}
		if (item.outputId == selectedOutput_ && item.slice == selectedSlice_) {
			return std::make_pair(item.outputId, item.slice);
		}
		hit = std::make_pair(item.outputId, item.slice);
	}
	return hit;
}

void SurfaceEditor::snapTargets(std::vector<double> &xs, std::vector<double> &ys) const
{
	xs = {0.0, 0.5, 1.0};
	ys = {0.0, 0.5, 1.0};
	for (const Item &item : items()) {
		if (item.outputId == selectedOutput_ && item.slice == selectedSlice_) {
			continue;
		}
		auto b = quadBounds(item.input);
		xs.push_back(b[0]);
		xs.push_back(b[0] + b[2]);
		ys.push_back(b[1]);
		ys.push_back(b[1] + b[3]);
	}
}

Quad SurfaceEditor::moved(QPointF mouse, bool snap) const
{
	Vec2 a = toSurface(dragStart_), b = toSurface(mouse);
	Quad q = offsetQuad(dragStartQuad_, b.x - a.x, b.y - a.y);
	if (!snap) {
		return q;
	}

	std::vector<double> xs, ys;
	snapTargets(xs, ys);
	QRectF c = canvasRect();
	auto bounds = quadBounds(q);
	double dx = snapOffset({bounds[0], bounds[0] + bounds[2]}, xs, kSnapPixels / std::max(1.0, c.width()));
	double dy = snapOffset({bounds[1], bounds[1] + bounds[3]}, ys, kSnapPixels / std::max(1.0, c.height()));
	return offsetQuad(q, dx, dy);
}

Quad SurfaceEditor::resized(QPointF mouse, bool snap, bool keepAspect) const
{
	auto b = quadBounds(dragStartQuad_);
	const Vec2 corners[4] = {{b[0], b[1]}, {b[0] + b[2], b[1]}, {b[0] + b[2], b[1] + b[3]}, {b[0], b[1] + b[3]}};
	const Vec2 anchor = corners[(dragCorner_ + 2) % 4];
	Vec2 p = toSurface(mouse);

	QRectF c = canvasRect();
	if (snap) {
		std::vector<double> xs, ys;
		snapTargets(xs, ys);
		p.x += snapOffset({p.x}, xs, kSnapPixels / std::max(1.0, c.width()));
		p.y += snapOffset({p.y}, ys, kSnapPixels / std::max(1.0, c.height()));
	}

	// Work in canvas pixels so the aspect ratio is the real one.
	const QSize canvas = canvasPixels();
	const double cw = canvas.width(), ch = canvas.height();
	double w = std::max(kMinSlicePixels, std::abs(p.x - anchor.x) * cw);
	double h = std::max(kMinSlicePixels, std::abs(p.y - anchor.y) * ch);
	if (keepAspect && b[2] > 0 && b[3] > 0) {
		double aspect = (b[2] * cw) / (b[3] * ch);
		if (w / aspect > h) {
			h = w / aspect;
		} else {
			w = h * aspect;
		}
	}

	const double signX = (dragCorner_ == 1 || dragCorner_ == 2) ? 1.0 : -1.0;
	const double signY = (dragCorner_ == 2 || dragCorner_ == 3) ? 1.0 : -1.0;
	const double nx = signX > 0 ? anchor.x : anchor.x - w / cw;
	const double ny = signY > 0 ? anchor.y : anchor.y - h / ch;
	const double nw = w / cw, nh = h / ch;

	// Scale every corner from the old bounds into the new ones, which keeps
	// any corner-pin shape intact.
	Quad q;
	for (int i = 0; i < 4; ++i) {
		const Vec2 &s = dragStartQuad_[i];
		double u = b[2] > 0 ? (s.x - b[0]) / b[2] : 0.0;
		double v = b[3] > 0 ? (s.y - b[1]) / b[3] : 0.0;
		q[i] = {nx + u * nw, ny + v * nh};
	}
	return q;
}

void SurfaceEditor::applyInput(const Quad &input)
{
	// Live preview on the outputs; the controller records undo when the
	// edit begins and commits (save, list refresh) when it ends.
	controller_->previewSliceInput(selectedOutput_, selectedSlice_, input);
	update();
}

void SurfaceEditor::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	p.setRenderHint(QPainter::Antialiasing);
	p.fillRect(rect(), palette().color(QPalette::Window).darker(115));

	const QRectF canvas = canvasRect();
	QImage thumb = snapshot_ ? snapshot_->latest() : QImage();
	if (!thumb.isNull()) {
		p.drawImage(canvas, thumb);
	} else {
		p.fillRect(canvas, QColor(24, 24, 24));
	}
	// Dim the canvas so the slice boxes read clearly on top of it.
	p.fillRect(canvas, QColor(0, 0, 0, 90));
	p.setPen(QPen(QColor(255, 255, 255, 120), 1));
	p.setBrush(Qt::NoBrush);
	p.drawRect(canvas);

	std::vector<Item> all = items();
	std::stable_partition(all.begin(), all.end(), [this](const Item &i) {
		return !(i.outputId == selectedOutput_ && i.slice == selectedSlice_);
	});

	QFont titleFont = font();
	titleFont.setBold(true);
	for (const Item &item : all) {
		const bool selected = item.outputId == selectedOutput_ && item.slice == selectedSlice_;
		QPolygonF poly;
		for (const Vec2 &v : item.input) {
			poly << toWidget(v);
		}

		QColor color = rgb(item.color, item.enabled ? 255 : 110);
		QBrush fill(rgb(item.color, selected ? 70 : 40), item.missing ? Qt::BDiagPattern : Qt::SolidPattern);
		QPen pen(selected ? QColor(Qt::white) : color, selected ? 2.5 : 1.75);
		if (item.missing || !item.enabled) {
			pen.setStyle(Qt::DashLine);
		}
		p.setPen(pen);
		p.setBrush(fill);
		p.drawPolygon(poly);

		QRectF box = poly.boundingRect().adjusted(4, 4, -4, -4);
		if (box.width() > 30 && box.height() > 16) {
			p.save();
			p.setClipRect(box);
			p.setPen(Qt::white);
			p.setFont(titleFont);
			QRectF titleRect = box;
			titleRect.setHeight(QFontMetricsF(titleFont).height());
			p.drawText(titleRect, Qt::AlignLeft | Qt::AlignTop, item.title);
			p.setFont(font());
			p.setPen(QColor(255, 255, 255, 200));
			p.drawText(box.adjusted(0, titleRect.height(), 0, 0), Qt::AlignLeft | Qt::AlignTop, item.detail);
			p.restore();
		}
	}

	QRectF sel = selectedBoundsWidget();
	if (!sel.isNull()) {
		p.setPen(QPen(Qt::black, 1));
		p.setBrush(Qt::white);
		for (QPointF c : {sel.topLeft(), sel.topRight(), sel.bottomRight(), sel.bottomLeft()}) {
			p.drawRect(QRectF(c.x() - kHandleSize / 2, c.y() - kHandleSize / 2, kHandleSize, kHandleSize));
		}
	}

	if (all.empty()) {
		p.setPen(QColor(255, 255, 255, 200));
		p.drawText(canvas, Qt::AlignCenter | Qt::TextWordWrap,
			   "No outputs yet.\nClick \"Set up displays\" to add every connected display.");
	}
}

void SurfaceEditor::mousePressEvent(QMouseEvent *event)
{
	if (event->button() != Qt::LeftButton) {
		return;
	}
	const QPointF pos = event->position();

	int corner = handleAt(pos);
	if (corner >= 0) {
		drag_ = Drag::Resize;
		dragCorner_ = corner;
	} else if (auto hit = itemAt(pos)) {
		if (hit->first != selectedOutput_ || hit->second != selectedSlice_) {
			selectedOutput_ = hit->first;
			selectedSlice_ = hit->second;
			emit selectionChanged(QString::fromStdString(selectedOutput_), selectedSlice_);
		}
		drag_ = Drag::Move;
	} else {
		return;
	}

	if (const Slice *s = selectedSlice()) {
		dragStart_ = pos;
		dragStartQuad_ = s->input;
		controller_->beginSliceEdit();
	} else {
		drag_ = Drag::None;
	}
	update();
}

void SurfaceEditor::mouseMoveEvent(QMouseEvent *event)
{
	const QPointF pos = event->position();
	const bool snap = !(event->modifiers() & Qt::AltModifier);

	if (drag_ == Drag::Move) {
		applyInput(moved(pos, snap));
		return;
	}
	if (drag_ == Drag::Resize) {
		applyInput(resized(pos, snap, !(event->modifiers() & Qt::ShiftModifier)));
		return;
	}

	int corner = handleAt(pos);
	if (corner == 0 || corner == 2) {
		setCursor(Qt::SizeFDiagCursor);
	} else if (corner == 1 || corner == 3) {
		setCursor(Qt::SizeBDiagCursor);
	} else if (itemAt(pos)) {
		setCursor(Qt::SizeAllCursor);
	} else {
		unsetCursor();
	}
}

void SurfaceEditor::mouseReleaseEvent(QMouseEvent *)
{
	finishDrag();
}

void SurfaceEditor::focusOutEvent(QFocusEvent *event)
{
	// A lost mouse release must not leave an edit open (which would also
	// keep undo/redo disabled).
	finishDrag();
	QWidget::focusOutEvent(event);
}

void SurfaceEditor::finishDrag()
{
	// Clear local state first: endSliceEdit emits layoutChanged, which
	// calls back into finishDrag.
	const bool dragging = drag_ != Drag::None;
	drag_ = Drag::None;
	dragCorner_ = -1;
	if (dragging) {
		controller_->endSliceEdit();
	}
}

void SurfaceEditor::keyPressEvent(QKeyEvent *event)
{
	const Slice *s = selectedSlice();
	if (!s) {
		QWidget::keyPressEvent(event);
		return;
	}
	const QSize canvas = canvasPixels();
	const double step = (event->modifiers() & Qt::ShiftModifier) ? 10.0 : 1.0;
	double dx = 0, dy = 0;
	switch (event->key()) {
	case Qt::Key_Left:
		dx = -step;
		break;
	case Qt::Key_Right:
		dx = step;
		break;
	case Qt::Key_Up:
		dy = -step;
		break;
	case Qt::Key_Down:
		dy = step;
		break;
	default:
		QWidget::keyPressEvent(event);
		return;
	}
	controller_->beginSliceEdit();
	applyInput(offsetQuad(s->input, dx / canvas.width(), dy / canvas.height()));
	controller_->endSliceEdit();
}

} // namespace pm
