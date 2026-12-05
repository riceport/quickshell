#include "wm_provider.hpp"

#include <cmath>

#include <qbytearray.h>
#include <qcursor.h>
#include <qguiapplication.h>
#include <qjsondocument.h>
#include <qjsonarray.h>
#include <qjsonobject.h>
#include <qscreen.h>
#include <qstring.h>

#include "build.hpp"
#include "panel_window.hpp"
#include "system/gamma.hpp"
#include "wm_link.hpp"
#include "taskbar.hpp"

namespace qs::windows {

namespace {

QString fieldText(const QJsonValue& value) {
	if (value.isArray() || value.isObject()) {
		return QString::fromUtf8(QJsonDocument::fromVariant(value.toVariant()).toJson(QJsonDocument::Compact));
	}
	return value.toVariant().toString();
}

QByteArray layersText(const QJsonObject& monitors) {
	QString text;
	for (auto it = monitors.begin(); it != monitors.end(); ++it) {
		text += QStringLiteral("Monitor %1:\n").arg(it.key());
		const auto levels = it.value().toObject().value("levels").toObject();
		for (auto level = levels.begin(); level != levels.end(); ++level) {
			text += QStringLiteral("\tLayer level %1:\n").arg(level.key());
			for (const auto layer: level.value().toArray()) {
				const auto item = layer.toObject();
				text += QStringLiteral("\t\tLayer %1: xywh: %2 %3 %4 %5, namespace: %6, pid: %7\n")
				            .arg(fieldText(item.value("address")), fieldText(item.value("x")),
				                 fieldText(item.value("y")), fieldText(item.value("w")),
				                 fieldText(item.value("h")), fieldText(item.value("namespace")),
				                 fieldText(item.value("pid")));
			}
		}
	}
	return text.toUtf8();
}

QByteArray sunset(const QString& args) {
	auto* gamma = sys::GammaController::instance();
	if (args == "identity") {
		gamma->setTemperature(0);
		return "ok";
	}
	if (args == "temperature") return QByteArray::number(gamma->temperature());
	if (args.startsWith("temperature ")) {
		bool ok = false;
		const auto temperature = args.mid(12).toInt(&ok);
		if (!ok || temperature < 1000 || temperature > 20000) return "invalid temperature";
		gamma->setTemperature(temperature);
		return "ok";
	}
	return "unknown hyprsunset request";
}

QByteArray brightness(const QString& args) {
	auto* screen = QGuiApplication::screenAt(QCursor::pos());
	if (screen == nullptr) screen = QGuiApplication::primaryScreen();
	if (screen == nullptr) return "could not find a display";
	auto* gamma = sys::GammaController::instance();
	if (args == "get") return QByteArray::number(std::lround(gamma->brightness(screen->name()) * 100.0));
	bool numeric = false;
	const auto percent = args.toInt(&numeric);
	if (!numeric || percent < 1 || percent > 100) return "invalid brightness value";
	gamma->setBrightness(screen->name(), percent / 100.0);
	return "ok";
}

QByteArray answer(const QString& text) {
	auto commandLine = text.trimmed();
	auto json = false;
	const auto slash = commandLine.indexOf(u'/');
	const auto whitespace = commandLine.indexOf(u' ');
	if (slash >= 0 && (whitespace < 0 || slash < whitespace)) {
		json = commandLine.first(slash).contains(u'j');
		commandLine = commandLine.mid(slash + 1).trimmed();
	}

	const auto separator = commandLine.indexOf(u' ');
	const auto command = separator < 0 ? commandLine : commandLine.first(separator);
	const auto args = separator < 0 ? QString() : commandLine.mid(separator + 1).trimmed();
	if (command == "layers") {
		const auto layers = WinPanelWindow::ipcLayers();
		return json ? QJsonDocument(layers).toJson(QJsonDocument::Compact) : layersText(layers);
	}
	if (command == "version") {
		if (!json) return "Riceport " QS_VERSION " (revision " GIT_REVISION ")";
		return QJsonDocument(QJsonObject {
		                         {"branch", QStringLiteral("Riceport")},
		                         {"commit", QStringLiteral(GIT_REVISION)},
		                         {"dirty", false},
		                         {"tag", QStringLiteral(QS_VERSION)},
		                         {"flags", QJsonArray {}},
		                     })
		    .toJson(QJsonDocument::Compact);
	}
	if (command == "hyprsunset") return sunset(args);
	if (command == "riceport-brightness") return brightness(args);
	if (command == "globalshortcuts") return json ? QByteArray("[]") : QByteArray();
	return "unknown request";
}

} // namespace

void startWmProvider() {
	WmLink::instance()->setRequestHandler(&answer);
	WmLink::instance()->start();
	TaskbarManager::instance()->setSuppressSnapBar(true);
}

} // namespace qs::windows
