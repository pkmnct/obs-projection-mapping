#include "plugin/identify-overlay.hpp"

#include <QPainter>
#include <QScreen>
#include <QTimer>

namespace pm {

void IdentifyOverlay::show(QScreen *screen, const QString &title, const QString &detail, QColor color)
{
	auto *overlay = new IdentifyOverlay(screen, title, detail, color);
	overlay->QWidget::show();
	overlay->raise();
	QTimer::singleShot(3000, overlay, &QWidget::close);
}

IdentifyOverlay::IdentifyOverlay(QScreen *screen, const QString &title, const QString &detail, QColor color)
	: QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint |
				   Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus),
	  title_(title),
	  detail_(detail),
	  color_(color)
{
	setAttribute(Qt::WA_TranslucentBackground);
	setAttribute(Qt::WA_ShowWithoutActivating);
	setAttribute(Qt::WA_DeleteOnClose);
	// setScreen first so mixed-DPI desktops place it on the right monitor.
	setScreen(screen);
	setGeometry(screen->geometry());
}

void IdentifyOverlay::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	p.setRenderHint(QPainter::Antialiasing);

	// Border around the whole display so its edges are obvious.
	const int border = std::max(6, height() / 80);
	p.setPen(QPen(color_, border));
	p.setBrush(Qt::NoBrush);
	p.drawRect(rect().adjusted(border / 2, border / 2, -border / 2, -border / 2));

	QFont titleFont = font();
	titleFont.setBold(true);
	titleFont.setPixelSize(std::max(24, height() / 6));
	QFont detailFont = font();
	detailFont.setPixelSize(std::max(14, height() / 22));

	QRect panel = rect().adjusted(width() / 10, height() / 4, -width() / 10, -height() / 4);
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(0, 0, 0, 190));
	p.drawRoundedRect(panel, 16, 16);

	p.setPen(color_);
	p.setFont(titleFont);
	QRect titleRect = panel.adjusted(0, panel.height() / 10, 0, -panel.height() / 2);
	p.drawText(titleRect, Qt::AlignCenter | Qt::TextWordWrap, title_);

	p.setPen(Qt::white);
	p.setFont(detailFont);
	p.drawText(panel.adjusted(0, panel.height() / 2, 0, 0), Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap,
		   detail_);
}

} // namespace pm
