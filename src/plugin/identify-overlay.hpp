#pragma once

#include <QColor>
#include <QString>
#include <QWidget>

class QScreen;

namespace pm {

// Briefly shows a large label on a monitor, like the Identify button in the
// Windows display settings. Deletes itself.
class IdentifyOverlay : public QWidget {
	Q_OBJECT

public:
	static void show(QScreen *screen, const QString &title, const QString &detail, QColor color);

protected:
	void paintEvent(QPaintEvent *event) override;

private:
	IdentifyOverlay(QScreen *screen, const QString &title, const QString &detail, QColor color);

	QString title_;
	QString detail_;
	QColor color_;
};

} // namespace pm
