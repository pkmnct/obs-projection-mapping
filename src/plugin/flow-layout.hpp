#pragma once

#include <QLayout>
#include <QStyle>
#include <QWidget>

#include <algorithm>
#include <vector>

namespace pm {

// Lays widgets out left to right and wraps to a new row when the width runs
// out, so a toolbar-like row narrows the dock instead of widening it.
class FlowLayout : public QLayout {
public:
	explicit FlowLayout(QWidget *parent = nullptr, int spacing = 6) : QLayout(parent), spacing_(spacing) {}
	~FlowLayout() override
	{
		while (QLayoutItem *item = takeAt(0)) {
			delete item;
		}
	}

	void addItem(QLayoutItem *item) override { items_.push_back(item); }
	int count() const override { return (int)items_.size(); }
	QLayoutItem *itemAt(int index) const override
	{
		return index >= 0 && index < count() ? items_[(size_t)index] : nullptr;
	}
	QLayoutItem *takeAt(int index) override
	{
		if (index < 0 || index >= count()) {
			return nullptr;
		}
		QLayoutItem *item = items_[(size_t)index];
		items_.erase(items_.begin() + index);
		return item;
	}

	Qt::Orientations expandingDirections() const override { return {}; }
	bool hasHeightForWidth() const override { return true; }
	int heightForWidth(int width) const override { return doLayout(QRect(0, 0, width, 0), true); }
	// The minimum height also depends on how many rows the width forces, or
	// a narrow dock would size the header for a single row and clip it.
	int minimumHeightForWidth(int width) const override { return heightForWidth(width); }
	void setGeometry(const QRect &rect) override
	{
		QLayout::setGeometry(rect);
		doLayout(rect, false);
	}
	QSize sizeHint() const override { return minimumSize(); }
	QSize minimumSize() const override
	{
		// As narrow as the widest item: everything else can wrap.
		QSize size;
		for (const QLayoutItem *item : items_) {
			size = size.expandedTo(item->minimumSize());
		}
		const QMargins m = contentsMargins();
		return size + QSize(m.left() + m.right(), m.top() + m.bottom());
	}

private:
	int doLayout(const QRect &rect, bool measureOnly) const
	{
		const QMargins m = contentsMargins();
		const QRect area = rect.adjusted(m.left(), m.top(), -m.right(), -m.bottom());
		struct Placed {
			QLayoutItem *item;
			QSize hint;
		};
		std::vector<Placed> row;
		int x = area.x(), y = area.y(), rowHeight = 0;

		// Items that expand horizontally (a filter box) share what is left
		// of the row.
		auto flush = [&] {
			if (!measureOnly) {
				int expanding = 0;
				for (const Placed &p : row) {
					expanding += (p.item->expandingDirections() & Qt::Horizontal) ? 1 : 0;
				}
				const int spare = std::max(0, area.right() + 1 - (x - spacing_));
				int left = area.x();
				for (const Placed &p : row) {
					QSize size = p.hint;
					if (expanding > 0 && (p.item->expandingDirections() & Qt::Horizontal)) {
						size.setWidth(size.width() + spare / expanding);
					}
					p.item->setGeometry(QRect(QPoint(left, y), size));
					left += size.width() + spacing_;
				}
			}
			row.clear();
		};

		for (QLayoutItem *item : items_) {
			if (item->isEmpty()) {
				continue;
			}
			const QSize hint = item->sizeHint().boundedTo(QSize(std::max(1, area.width()), 1 << 20));
			if (x > area.x() && x + hint.width() > area.right() + 1) {
				flush();
				x = area.x();
				y += rowHeight + spacing_;
				rowHeight = 0;
			}
			row.push_back({item, hint});
			x += hint.width() + spacing_;
			rowHeight = std::max(rowHeight, hint.height());
		}
		flush();
		return y + rowHeight - rect.y() + m.bottom();
	}

	std::vector<QLayoutItem *> items_;
	int spacing_;
};

} // namespace pm
