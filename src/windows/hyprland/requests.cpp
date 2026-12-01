#include "connection.hpp"

#include <cmath>
#include <utility>

#include <qcbormap.h>
#include <qguiapplication.h>
#include <qjsonarray.h>
#include <qjsondocument.h>
#include <qjsonobject.h>
#include <qstringlist.h>
#include <qt_windows.h>
#include <qvariant.h>

#include "build.hpp"
#include "../panel_window.hpp"
#include "../system/gamma.hpp"
#include "../system/keyboard.hpp"
#include "hyprland_toplevel.hpp"
#include "monitor.hpp"
#include "workspace.hpp"

namespace qs::hyprland::ipc {

namespace {

constexpr QLatin1StringView BatchPrefix("[[BATCH]]");

QStringList batchCommands(QStringView text) {
	QStringList commands;
	QString command;
	for (qsizetype i = 0; i < text.size(); ++i) {
		const auto ch = text.at(i);
		if (ch == u'\\' && i + 1 < text.size() && (text.at(i + 1) == u';' || text.at(i + 1) == u'\\')) {
			command += text.at(++i);
		} else if (ch == u';') {
			commands.append(std::exchange(command, QString {}));
		} else {
			command += ch;
		}
	}
	commands.append(command);
	return commands;
}

QString fieldText(const QJsonValue& value) {
	if (value.isArray() || value.isObject()) {
		return QString::fromUtf8(QJsonDocument::fromVariant(value.toVariant()).toJson(QJsonDocument::Compact));
	}
	return value.toVariant().toString();
}

QString describe(const QString& command, const QJsonObject& object) {
	if (object.isEmpty()) return {};

	QString text;
	if (command == "clients" || command == "activewindow") {
		auto address = object.value("address").toString();
		if (address.startsWith("0x")) address.remove(0, 2);
		text = QStringLiteral("Window %1 -> %2:\n").arg(address, object.value("title").toString());
	} else if (command == "workspaces" || command == "activeworkspace") {
		text = QStringLiteral("workspace ID %1 (%2) on monitor %3:\n")
		           .arg(fieldText(object.value("id")), object.value("name").toString(), object.value("monitor").toString());
	} else if (command == "monitors") {
		text = QStringLiteral("Monitor %1 (ID %2):\n")
		           .arg(object.value("name").toString(), fieldText(object.value("id")));
	}

	for (auto it = object.begin(); it != object.end(); ++it) {
		text += QStringLiteral("\t%1: %2\n").arg(it.key(), fieldText(it.value()));
	}
	return text;
}

QByteArray render(const QString& command, const QJsonObject& object, bool json) {
	return json ? QJsonDocument(object).toJson(QJsonDocument::Compact) : describe(command, object).toUtf8();
}

QByteArray render(const QString& command, const QJsonArray& objects, bool json) {
	if (json) return QJsonDocument(objects).toJson(QJsonDocument::Compact);
	QStringList records;
	for (const auto& entry: objects) records.append(describe(command, entry.toObject()));
	return records.join(u'\n').toUtf8();
}

QJsonObject keyboard() {
	auto* watcher = qs::windows::sys::KeyboardLayoutWatcher::instance();
	watcher->check();
	return {
	    {"name", QStringLiteral("windows-keyboard")},
	    {"active_keymap", watcher->currentName()},
	    {"capsLock", (GetKeyState(VK_CAPITAL) & 1) != 0},
	    {"numLock", (GetKeyState(VK_NUMLOCK) & 1) != 0},
	    {"main", true},
	};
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
	auto* gamma = qs::windows::sys::GammaController::instance();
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

}

QByteArray HyprlandIpc::request(const QString& text, bool inheritedJson) {
	auto commandLine = text.trimmed();
	auto json = inheritedJson;
	const auto slash = commandLine.indexOf(u'/');
	const auto whitespace = commandLine.indexOf(u' ');
	if (!commandLine.startsWith(BatchPrefix) && slash >= 0 && (whitespace < 0 || slash < whitespace)) {
		json = commandLine.first(slash).contains(u'j');
		commandLine = commandLine.mid(slash + 1).trimmed();
	}

	if (commandLine.startsWith(BatchPrefix)) {
		QByteArray result;
		for (const auto& command: batchCommands(QStringView(commandLine).mid(BatchPrefix.size()))) {
			if (command.trimmed().isEmpty()) continue;
			if (!result.isEmpty()) result += "\n\n";
			result += this->request(command, json);
		}
		return result;
	}

	const auto separator = commandLine.indexOf(u' ');
	const auto command = separator < 0 ? commandLine : commandLine.first(separator);
	const auto args = separator < 0 ? QString() : commandLine.mid(separator + 1).trimmed();
	if (command == "clients") {
		this->flushIpcObjects();
		QJsonArray clients;
		for (auto* client: this->mToplevels.valueList()) {
			clients.append(QJsonObject::fromVariantMap(client->bindableLastIpcObject().value()));
		}
		return render(command, clients, json);
	}
	if (command == "activewindow") {
		this->flushIpcObjects();
		auto* client = this->bActiveToplevel.value();
		return render(command, client == nullptr ? QJsonObject()
		                                        : QJsonObject::fromVariantMap(client->bindableLastIpcObject().value()), json);
	}
	if (command == "workspaces") {
		QJsonArray workspaces;
		for (auto* workspace: this->mWorkspaces.valueList()) {
			workspaces.append(QJsonObject::fromVariantMap(workspace->lastIpcObject()));
		}
		return render(command, workspaces, json);
	}
	if (command == "activeworkspace") {
		auto* workspace = this->bFocusedWorkspace.value();
		return render(command, workspace == nullptr ? QJsonObject()
		                                           : QJsonObject::fromVariantMap(workspace->lastIpcObject()), json);
	}
	if (command == "monitors") {
		QJsonArray monitors;
		for (auto* monitor: this->mMonitors.valueList()) {
			monitors.append(QJsonObject::fromVariantMap(monitor->lastIpcObject()));
		}
		return render(command, monitors, json);
	}
	if (command == "layers") {
		const auto layers = qs::windows::WinPanelWindow::ipcLayers();
		return json ? QJsonDocument(layers).toJson(QJsonDocument::Compact) : layersText(layers);
	}
	if (command == "devices") {
		const auto keys = keyboard();
		if (!json) {
			return "mice:\n\nKeyboards:\n" + describe(command, keys).toUtf8()
			     + "\nTablets:\n\nTouch:\n\nSwitches:\n";
		}
		return render(command, QJsonObject {{"mice", QJsonArray {}}, {"keyboards", QJsonArray {keys}},
		                                    {"tablets", QJsonArray {}}, {"touch", QJsonArray {}},
		                                    {"switches", QJsonArray {}}}, true);
	}
	if (command == "cursorpos") {
		POINT position {};
		if (!GetCursorPos(&position)) return "could not read cursor position";
		if (!json) return QByteArray::number(position.x) + ", " + QByteArray::number(position.y);
		return render(command, QJsonObject {{"x", static_cast<int>(position.x)}, {"y", static_cast<int>(position.y)}}, true);
	}
	if (command == "version") {
		if (!json) return "Riceport " QS_VERSION " (revision " GIT_REVISION ")";
		return render(command, QJsonObject {{"branch", QStringLiteral("Riceport")}, {"commit", QStringLiteral(GIT_REVISION)},
		                                    {"dirty", false}, {"tag", QStringLiteral(QS_VERSION)}, {"flags", QJsonArray {}}}, true);
	}
	if (command == "dispatch" && !args.isEmpty()) {
		this->dispatch(args);
		return "ok";
	}
	if (command == "getoption") {
		return this->mTracker->hyprQuery({
		    {QStringLiteral("t"), command}, {QStringLiteral("name"), args}, {QStringLiteral("json"), json},
		});
	}
	if (command == "keyword") {
		const auto split = args.indexOf(u' ');
		if (split < 0) return "missing keyword value";
		return this->mTracker->hyprQuery({
		    {QStringLiteral("t"), command}, {QStringLiteral("name"), args.first(split)},
		    {QStringLiteral("value"), args.mid(split + 1).trimmed()},
		});
	}
	if (command == "reload") return this->mTracker->hyprQuery({{QStringLiteral("t"), command}});
	if (command == "hyprsunset") return sunset(args);
	if (command == "riceport-brightness") {
		auto* monitor = this->bFocusedMonitor.value();
		auto* screen = monitor != nullptr ? monitor->screen() : QGuiApplication::primaryScreen();
		if (!screen) return "could not find a display";
		auto* gamma = qs::windows::sys::GammaController::instance();
		if (args == "get") return QByteArray::number(std::lround(gamma->brightness(screen->name()) * 100.0));
		bool numeric = false;
		const auto percent = args.toInt(&numeric);
		if (!numeric || percent < 1 || percent > 100) return "invalid brightness value";
		gamma->setBrightness(screen->name(), percent / 100.0);
		return "ok";
	}
	if (command == "binds" || command == "workspacerules" || command == "globalshortcuts" || command == "animations") {
		return json ? QByteArray("[]") : QByteArray();
	}
	return "unknown request";
}

}
