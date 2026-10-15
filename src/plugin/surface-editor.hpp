#pragma once

#include "core/layout.hpp"

#include <QWidget>

#include <memory>
#include <optional>
#include <utility>
#include <string>
#include <vector>

class QTimer;

namespace pm {

class CanvasSnapshot;
class MappingController;

// Arrangement view in the spirit of the Windows display settings: the OBS
// canvas with a live thumbnail, and every projection slice drawn as a
// coloured box that can be dragged, resized and snapped into place. The box
// is the region of the canvas that slice shows.
class SurfaceEditor : public QWidget {
	Q_OBJECT

public:
	explicit SurfaceEditor(MappingController *controller, QWidget *parent = nullptr);
	~SurfaceEditor() override;

	// Updates the highlighted slice without emitting selectionChanged.
	void setSelection(const std::string &outputId, int slice);

	QSize sizeHint() const override { return QSize(480, 300); }

signals:
	void selectionChanged(const QString &outputId, int slice);

protected:
	void paintEvent(QPaintEvent *event) override;
	void mousePressEvent(QMouseEvent *event) override;
	void mouseMoveEvent(QMouseEvent *event) override;
	void mouseReleaseEvent(QMouseEvent *event) override;
	void keyPressEvent(QKeyEvent *event) override;
	void showEvent(QShowEvent *event) override;
	void hideEvent(QHideEvent *event) override;
	void focusOutEvent(QFocusEvent *event) override;

private:
	struct Item {
		std::string outputId;
		int slice = 0;
		Quad input;
		uint32_t color = 0;
		QString title;
		QString detail;
		bool missing = false;
		bool enabled = true;
	};

	enum class Drag { None, Move, Resize };

	std::vector<Item> items() const;
	QSize canvasPixels() const;
	QRectF canvasRect() const;
	QPointF toWidget(Vec2 p) const;
	Vec2 toSurface(QPointF p) const;
	QRectF selectedBoundsWidget() const;
	int handleAt(QPointF pos) const;
	// (output id, slice index) under the cursor.
	std::optional<std::pair<std::string, int>> itemAt(QPointF pos) const;
	const Slice *selectedSlice() const;

	void snapTargets(std::vector<double> &xs, std::vector<double> &ys) const;
	Quad moved(QPointF mouse, bool snap) const;
	Quad resized(QPointF mouse, bool snap, bool keepAspect) const;
	void applyInput(const Quad &input);
	void finishDrag(); // commit any edit in progress

	MappingController *controller_;
	std::unique_ptr<CanvasSnapshot> snapshot_;
	QTimer *refreshTimer_;

	std::string selectedOutput_;
	int selectedSlice_ = -1;

	Drag drag_ = Drag::None;
	int dragCorner_ = -1;
	QPointF dragStart_;
	Quad dragStartQuad_;
};

} // namespace pm
