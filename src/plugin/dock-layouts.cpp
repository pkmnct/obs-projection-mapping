#include "plugin/dock-layouts.hpp"

#include <obs-module.h>

#include <QAction>
#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QSaveFile>

#include <algorithm>
#include <utility>
#include <vector>

namespace pm {

namespace {

// Bumped if the state format ever needs migrating. The state itself is
// Qt's QMainWindow::saveState() data, versioned by Qt.
constexpr int kDockStateVersion = 1;

struct Preset {
	QString name;
	QByteArray state;
};

QString storePath()
{
	char *path = obs_module_config_path("dock-layouts.json");
	if (!path) {
		return {};
	}
	const QString result = QString::fromUtf8(path);
	bfree(path);
	return result;
}

std::vector<Preset> loadPresets()
{
	std::vector<Preset> presets;
	QFile file(storePath());
	if (!file.open(QIODevice::ReadOnly)) {
		return presets;
	}
	const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
	for (const QJsonValue &value : root.value("presets").toArray()) {
		const QJsonObject o = value.toObject();
		Preset p{o.value("name").toString(), QByteArray::fromBase64(o.value("state").toString().toLatin1())};
		if (!p.name.isEmpty() && !p.state.isEmpty()) {
			presets.push_back(std::move(p));
		}
	}
	return presets;
}

bool savePresets(const std::vector<Preset> &presets)
{
	const QString path = storePath();
	if (path.isEmpty()) {
		return false;
	}
	QDir().mkpath(QFileInfo(path).absolutePath());

	QJsonArray array;
	for (const Preset &p : presets) {
		array.append(QJsonObject{{"name", p.name}, {"state", QString::fromLatin1(p.state.toBase64())}});
	}
	QSaveFile file(path);
	if (!file.open(QIODevice::WriteOnly)) {
		return false;
	}
	file.write(QJsonDocument(QJsonObject{{"version", kDockStateVersion}, {"presets", array}}).toJson());
	return file.commit();
}

void saveCurrent(QMainWindow *window)
{
	std::vector<Preset> presets = loadPresets();
	bool ok = false;
	const QString name = QInputDialog::getText(window, "Save dock layout", "Name:", QLineEdit::Normal, "VJ", &ok).trimmed();
	if (!ok || name.isEmpty()) {
		return;
	}

	auto existing = std::find_if(presets.begin(), presets.end(), [&](const Preset &p) { return p.name == name; });
	if (existing != presets.end() &&
	    QMessageBox::question(window, "Save dock layout",
				  QString("A layout named \"%1\" exists. Replace it?").arg(name)) != QMessageBox::Yes) {
		return;
	}
	Preset preset{name, window->saveState(kDockStateVersion)};
	if (existing != presets.end()) {
		*existing = std::move(preset);
	} else {
		presets.push_back(std::move(preset));
	}
	if (!savePresets(presets)) {
		QMessageBox::warning(window, "Save dock layout", "Could not write the dock layouts file.");
	}
}

void apply(QMainWindow *window, const Preset &preset)
{
	if (!window->restoreState(preset.state, kDockStateVersion)) {
		QMessageBox::warning(window, "Dock layout", QString("Could not apply \"%1\".").arg(preset.name));
	}
}

void remove(QMainWindow *window, const QString &name)
{
	std::vector<Preset> presets = loadPresets();
	std::erase_if(presets, [&](const Preset &p) { return p.name == name; });
	if (!savePresets(presets)) {
		QMessageBox::warning(window, "Dock layout", "Could not write the dock layouts file.");
	}
}

} // namespace

QMenu *createDockLayoutsMenu(QMainWindow *mainWindow)
{
	auto *menu = new QMenu(mainWindow);

	// Rebuilt on open, so layouts saved a moment ago are there and the
	// file is the only state.
	QObject::connect(menu, &QMenu::aboutToShow, menu, [menu, mainWindow] {
		menu->clear();
		const std::vector<Preset> presets = loadPresets();
		for (const Preset &p : presets) {
			QAction *action = menu->addAction(p.name);
			QObject::connect(action, &QAction::triggered, mainWindow, [mainWindow, p] { apply(mainWindow, p); });
		}
		if (!presets.empty()) {
			menu->addSeparator();
		}
		QAction *save = menu->addAction("Save Current Layout...");
		QObject::connect(save, &QAction::triggered, mainWindow, [mainWindow] { saveCurrent(mainWindow); });

		QMenu *del = menu->addMenu("Delete Layout");
		del->setEnabled(!presets.empty());
		for (const Preset &p : presets) {
			QObject::connect(del->addAction(p.name), &QAction::triggered, mainWindow,
					 [mainWindow, name = p.name] { remove(mainWindow, name); });
		}
	});
	return menu;
}

} // namespace pm
