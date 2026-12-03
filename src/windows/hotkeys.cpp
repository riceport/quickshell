#include "hotkeys.hpp"
#include <algorithm>
#include <memory>
#include <string>
#include <utility>

#include <qcoreapplication.h>
#include <qdir.h>
#include <qendian.h>
#include <qfile.h>
#include <qfileinfo.h>
#include <qhash.h>
#include <qjsonarray.h>
#include <qjsondocument.h>
#include <qjsonobject.h>
#include <qjsonvalue.h>
#include <qjsvalue.h>
#include <qlogging.h>
#include <qloggingcategory.h>
#include <qmetaobject.h>
#include <qobject.h>
#include <qpointer.h>
#include <qprocess.h>
#include <qqmlengine.h>
#include <qstandardpaths.h>
#include <qstring.h>
#include <qstringlist.h>
#include <qtimer.h>
#include <qvariant.h>

#include "../core/generation.hpp"
#include "../core/paths.hpp"
#include "services/notifications/server.hpp"
#include "../core/instanceinfo.hpp"
#include "../core/rootwrapper.hpp"
#include "../io/ipchandler.hpp"
#include "input_mask.hpp"
#include "key_names.hpp"
#include "keyboard_hook.hpp"
#include "system/keyboard.hpp"
#include "util.hpp"
#include "wm_mirror.hpp"

#include <shlwapi.h>
#pragma comment(lib, "shlwapi.lib")

namespace qs::windows::hotkeys {

namespace {

Q_LOGGING_CATEGORY(logHotkeys, "quickshell.windows.hotkeys", QtInfoMsg);

constexpr auto MESSAGE_WINDOW_CLASS = L"QuickshellHotkeys";
constexpr UINT WM_QS_HOOK_BASE = WM_APP + 16;
constexpr auto DEFAULT_FILE = "defaults/windows/keybinds.json";

constexpr int RELEASE_POLL_MS = 15;

bool isDown(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }

QString mechanismName(Bind::Mechanism mechanism) {
	switch (mechanism) {
	case Bind::Mechanism::Hotkey: return "hotkey";
	case Bind::Mechanism::Hook: return "hook";
	case Bind::Mechanism::Native: return "native";
	case Bind::Mechanism::Unavailable: return "unavailable";
	default: return "none";
	}
}

QString actionName(Bind::Action action) {
	switch (action) {
	case Bind::Action::Global: return "global";
	case Bind::Action::Dispatch: return "dispatch";
	case Bind::Action::Exec: return "exec";
	case Bind::Action::Ipc: return "ipc";
	case Bind::Action::Key: return "key";
	case Bind::Action::Reload: return "reload";
	case Bind::Action::Lua: return "lua";
	default: return "native";
	}
}

bool invokeWithString(QObject* object, const char* name, const QString& argument) {
	const auto* meta = object->metaObject();

	for (auto i = 0; i < meta->methodCount(); i++) {
		auto method = meta->method(i);
		if (method.name() != name || method.parameterCount() != 1) continue;

		switch (method.parameterMetaType(0).id()) {
		case QMetaType::QString:
			return method.invoke(object, Qt::DirectConnection, Q_ARG(QString, argument));
		case QMetaType::QVariant:
			return method.invoke(object, Qt::DirectConnection, Q_ARG(QVariant, QVariant(argument)));
		default:
			if (method.parameterMetaType(0) == QMetaType::fromType<QJSValue>()) {
				return method.invoke(object, Qt::DirectConnection, Q_ARG(QJSValue, QJSValue(argument)));
			}
		}
	}

	return false;
}

bool isConsoleProgram(const QString& program) {
	auto path = QFileInfo(program).isFile() ? program : QStandardPaths::findExecutable(program);
	if (path.isEmpty()) return false;

	QFile file(path);
	if (!file.open(QIODevice::ReadOnly)) return false;

	auto dos = file.read(0x40);
	if (dos.length() < 0x40 || !dos.startsWith("MZ")) return false;
	auto peOffset = qFromLittleEndian<quint32>(dos.constData() + 0x3c);

	if (!file.seek(peOffset)) return false;
	auto header = file.read(4 + 20 + 70);
	if (header.length() < 4 + 20 + 70 || !header.startsWith(QByteArray("PE\0\0", 4))) return false;

	auto subsystem = qFromLittleEndian<quint16>(header.constData() + 4 + 20 + 68);
	return subsystem == IMAGE_SUBSYSTEM_WINDOWS_CUI;
}

bool tryStartDetached(const QString& command) {
	auto parts = QProcess::splitCommand(command);
	if (parts.isEmpty()) return false;

	auto program = parts.takeFirst();
	if (!program.contains('/') && !program.contains('\\')) {
		auto local = QDir(QCoreApplication::applicationDirPath()).filePath(program);
		if (QFileInfo(local).isFile()) program = local;
	}

	auto process = QProcess();
	process.setProgram(program);
	process.setArguments(parts);
	process.setWorkingDirectory(QDir::homePath());

	if (isConsoleProgram(program)) {
		process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args) {
			args->flags &= ~static_cast<DWORD>(CREATE_NO_WINDOW);
			args->flags |= CREATE_NEW_CONSOLE;
			args->inheritHandles = false;
			args->startupInfo->dwFlags &= ~static_cast<DWORD>(STARTF_USESTDHANDLES);
			args->startupInfo->hStdInput = nullptr;
			args->startupInfo->hStdOutput = nullptr;
			args->startupInfo->hStdError = nullptr;
		});
	}

	if (process.startDetached()) return true;

	qCDebug(logHotkeys) << "Could not start" << command << ":" << process.errorString();
	return false;
}

void parseGlobalName(const QJsonObject& object, Bind& bind) {
	bind.name = object.value("name").toString();
	bind.appid = object.value("appid").toString("quickshell");

	if (auto colon = bind.name.indexOf(':'); colon != -1) {
		bind.appid = bind.name.left(colon);
		bind.name = bind.name.mid(colon + 1);
	}
}

HookTrigger::Kind triggerKind(const Bind& bind) {
	if (bind.combo.lone == 0) return HookTrigger::Combo;
	return bind.onRelease ? HookTrigger::Tap : HookTrigger::Hold;
}

QString bindBaseId(const QJsonObject& object) {
	auto action = object.value("action").toString();

	if (action == "global") {
		auto name = object.value("name").toString();
		auto appid = object.value("appid").toString("quickshell");
		if (auto colon = name.indexOf(':'); colon != -1) {
			appid = name.left(colon);
			name = name.mid(colon + 1);
		}
		return "global:" + appid + ":" + name;
	}

	if (action == "dispatch") return "dispatch:" + object.value("dispatch").toString();
	if (action == "exec") return "exec:" + object.value("command").toString();
	if (action == "key") return "key:" + object.value("key").toString();
	if (action == "native") return "native:" + object.value("keys").toString();
	if (action == "ipc") {
		return "ipc:" + object.value("target").toString() + ":" + object.value("function").toString();
	}

	return action;
}

QStringList defaultBindIds(const QJsonArray& binds) {
	auto counts = QHash<QString, int>();
	auto ids = QStringList();

	for (const auto& entry: binds) {
		auto id = bindBaseId(entry.toObject());
		counts[id]++;
		ids.append(id);
	}

	for (auto i = 0; i < ids.size(); i++) {
		if (counts.value(ids.at(i)) > 1) ids[i] += "@" + binds.at(i).toObject().value("keys").toString();
	}

	return ids;
}

QByteArray extendDefaults(const QJsonObject& user, const QByteArray& defaults) {
	auto defaultBinds = QJsonDocument::fromJson(defaults).object().value("binds").toArray();
	auto ids = defaultBindIds(defaultBinds);

	auto overrides = QHash<QString, QJsonObject>();
	auto added = QJsonArray();

	for (const auto& entry: user.value("binds").toArray()) {
		auto object = entry.toObject();
		auto base = object.value("base").toString();
		if (base.isEmpty()) added.append(object);
		else overrides.insert(base, object);
	}

	auto merged = QJsonArray();

	for (auto i = 0; i < defaultBinds.size(); i++) {
		auto object = defaultBinds.at(i).toObject();
		auto override = overrides.take(ids.at(i));

		auto keys = override.value("keys").toString();
		if (!keys.isEmpty()) object.insert("keys", keys);

		if (override.value("disabled").toBool()) {
			object = QJsonObject {
			    {"keys", object.value("keys")},
			    {"action", "native"},
			    {"disabled", object},
			};
		}

		merged.append(object);
	}

	for (const auto& base: overrides.keys()) {
		qCDebug(logHotkeys) << "Ignoring a change to" << base << "which is no longer a default bind";
	}

	for (const auto& entry: added) merged.append(entry);

	return QJsonDocument(QJsonObject {{"binds", merged}}).toJson(QJsonDocument::Compact);
}


} // namespace


HotkeyManager* HotkeyManager::instance() {
	static QPointer<HotkeyManager> manager; // NOLINT

	if (manager.isNull()) {
		manager = new HotkeyManager(QCoreApplication::instance());
	}

	return manager.data();
}

HotkeyManager::HotkeyManager(QObject* parent): QObject(parent) {
	WNDCLASSW wndClass {};
	wndClass.lpfnWndProc = &HotkeyManager::messageWindowProc;
	wndClass.hInstance = GetModuleHandleW(nullptr);
	wndClass.lpszClassName = MESSAGE_WINDOW_CLASS;
	RegisterClassW(&wndClass);

	this->messageWindow = CreateWindowExW(
	    0,
	    MESSAGE_WINDOW_CLASS,
	    L"",
	    0,
	    0,
	    0,
	    0,
	    0,
	    HWND_MESSAGE,
	    nullptr,
	    wndClass.hInstance,
	    nullptr
	);

	if (this->messageWindow == nullptr) {
		qCWarning(logHotkeys) << "Failed to create the hotkey message window, global shortcuts are "
		                         "unavailable.";
	}

	this->reloadTimer.setSingleShot(true);
	this->reloadTimer.setInterval(200);
	QObject::connect(&this->reloadTimer, &QTimer::timeout, this, &HotkeyManager::loadFile);
	QObject::connect(WmMirror::instance(), &WmMirror::hyprlandBindsChanged, this, &HotkeyManager::scheduleReload);

	auto* layouts = sys::KeyboardLayoutWatcher::instance();
	this->lastLayout = activeKeyboardLayout();
	QObject::connect(layouts, &sys::KeyboardLayoutWatcher::currentChanged, this, [this, layouts] {
		auto* layout = layouts->current();
		if (layout == this->lastLayout) return;
		this->lastLayout = layout;
		if (this->loaded) this->relayout();
	});

	this->releaseTimer.setInterval(RELEASE_POLL_MS);
	QObject::connect(&this->releaseTimer, &QTimer::timeout, this, &HotkeyManager::pollReleases);

	QObject::connect(&this->watcher, &QFileSystemWatcher::fileChanged, this, &HotkeyManager::scheduleReload);
	QObject::connect(&this->watcher, &QFileSystemWatcher::directoryChanged, this, &HotkeyManager::scheduleReload);
}

HotkeyManager::~HotkeyManager() {
	this->unregisterAll();
	KeyboardHook::stop();

	if (this->messageWindow != nullptr) {
		DestroyWindow(this->messageWindow);
		this->messageWindow = nullptr;
	}
}

void HotkeyManager::setShellDir(const QString& shellDir) {
	if (shellDir.isEmpty() || QDir::isRelativePath(shellDir)) return;
	if (this->loaded && shellDir == this->shellDir) return;

	this->shellDir = shellDir;
	this->loaded = true;
	this->parsed = false;
	this->loadFile();
}

void HotkeyManager::setProfile(QString profile) {
	if (profile != QStringLiteral("illogical-impulse") && profile != QStringLiteral("end4-pc"))
		profile.clear();
	if (profile == this->mProfile) return;

	this->mProfile = std::move(profile);
	if (this->loaded) this->loadFile();
}

void HotkeyManager::reload() {
	this->parsed = false;
	this->loadFile();
}

QString HotkeyManager::userFilePath() const {
	if (this->userFile.isEmpty()) return QString();
	if (!QDir::isRelativePath(this->userFile)) return this->userFile;
	auto base = QsPaths::windowsRoot();
	if (base.isEmpty()) base = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
	if (base.isEmpty()) return QString();
	return base + '/' + this->userFile;
}

QString HotkeyManager::profileFilePath() const {
	const auto root = QsPaths::windowsRoot();
	if (root.isEmpty() || this->mProfile.isEmpty()) return {};
	return root + QStringLiteral("/rices/") + this->mProfile + QStringLiteral("/keybinds.json");
}

QString HotkeyManager::readUserFile() const {
	auto file = QFile(this->defaultFilePath());
	if (this->defaultFilePath().isEmpty() || !file.open(QFile::ReadOnly)) return QString();
	return QJsonDocument::fromJson(file.readAll()).object().value("userFile").toString().trimmed();
}

QString HotkeyManager::defaultFilePath() const {
	if (this->shellDir.isEmpty()) return QString();
	return this->shellDir + '/' + DEFAULT_FILE;
}

void HotkeyManager::scheduleReload() { this->reloadTimer.start(); }

bool HotkeyManager::loadLua() {
	auto* mirror = WmMirror::instance();
	if (!mirror->hyprlandConfigRequested()) return false;
	if (mirror->hyprlandBindsKnown() && !mirror->hyprlandConfigLoaded()) return false;

	this->unregisterAll();
	this->binds.clear();
	qsizetype skipped = 0;
	for (const auto& entry: mirror->hyprlandBinds()) {
		const auto text = [&entry](const char* key) { return entry.value(QString::fromLatin1(key)).toString(); };
		const auto flag = [&entry](const char* key) { return entry.value(QString::fromLatin1(key)).toBool(); };
		if (!text("submap").isEmpty() || flag("mouse")) continue;
		auto bind = Bind();
		bind.keys = text("keys");
		bind.description = text("desc");
		bind.onRelease = flag("release");
		bind.repeat = flag("repeat");

		QString error;
		if (!parseKeys(bind.keys, bind.combo, error)) {
			qCDebug(logHotkeys).noquote() << "Hyprland bind" << bind.keys << "skipped:" << error;
			skipped++;
			continue;
		}

		if (text("disp") == "hl.dsp.global" && !text("arg").isEmpty()) {
			bind.action = Bind::Action::Global;
			parseGlobalName(QJsonObject {{"name", text("arg")}}, bind);
		} else {
			bind.action = Bind::Action::Lua;
			bind.luaFunction = static_cast<int>(entry.value(QStringLiteral("fn")).toInteger(-1));
			bind.argument = text("handler");
		}
		this->binds.append(bind);
	}

	this->parsed = true;
	this->mConfigPath = mirror->hyprlandConfigPath();
	this->loadedData.clear();
	if (mirror->hyprlandBindsOwnedByWm()) {
		KeyboardHook::stop();
		this->hookRunning = false;
		qCInfo(logHotkeys) << "riceport-wm listens for the" << this->binds.size() << "binds from" << this->mConfigPath;
		emit this->bindsChanged();
		return true;
	}
	this->registerAll();
	qCInfo(logHotkeys) << "Loaded" << this->binds.size() << "binds from" << this->mConfigPath << "(" << skipped
	                   << "need keys Windows cannot bind )";
	emit this->bindsChanged();
	return true;
}

void HotkeyManager::loadFile() {
	if (this->loadLua()) return;
	this->userFile = this->readUserFile();
	auto path = this->profileFilePath();
	if (path.isEmpty() || !QFileInfo::exists(path)) path = this->userFilePath();
	const auto usingUserFile = !path.isEmpty() && QFileInfo::exists(path);
	if (!usingUserFile) path = this->defaultFilePath();

	QByteArray data;
	auto file = QFile(path);
	if (path.isEmpty() || !file.open(QFile::ReadOnly)) path.clear();
	else data = file.readAll();

	auto extends = false;
	if (usingUserFile && !path.isEmpty()) {
		auto user = QJsonDocument::fromJson(data).object();
		if (user.value("extends").toString() == "defaults") {
			auto defaults = QFile(this->defaultFilePath());
			if (defaults.open(QFile::ReadOnly)) {
				data = extendDefaults(user, defaults.readAll());
				extends = true;
			}
		}
	}

	if (!this->parsed || path != this->mConfigPath || data != this->loadedData) {
		if (path.isEmpty()) {
			auto looked = QStringList {this->userFilePath(), this->defaultFilePath()};
			looked.removeAll(QString());
			qCWarning(logHotkeys).noquote() << "No keybinds file found (looked for" << looked.join(" and ")
			                                << "), global shortcuts are disabled.";
		}

		this->parsed = true;
		this->mConfigPath = path;
		this->loadedData = data;

		this->unregisterAll();
		this->parse(data, path);
		if (!extends && usingUserFile && !path.isEmpty()) this->mergeDefaults();
		this->registerAll();
		emit this->bindsChanged();
	}

	this->updateWatches();
}

void HotkeyManager::mergeDefaults() {
	auto defaultPath = this->defaultFilePath();
	auto file = QFile(defaultPath);
	if (defaultPath.isEmpty() || !file.open(QFile::ReadOnly)) return;

	auto data = file.readAll();
	auto introduced = QStringList();
	for (const auto& entry: QJsonDocument::fromJson(data).object().value("binds").toArray()) {
		auto object = entry.toObject();
		if (object.contains("since")) introduced.append(object.value("name").toString());
	}
	if (introduced.isEmpty()) return;

	auto userBinds = this->binds;
	this->parse(data, defaultPath);
	auto defaults = this->binds;
	this->binds = userBinds;

	for (const auto& bind: defaults) {
		if (bind.action != Bind::Action::Global || !introduced.contains(bind.name)) continue;

		auto taken = std::ranges::any_of(userBinds, [&](const Bind& existing) {
			return existing.combo == bind.combo
			    || ((existing.action == Bind::Action::Global || existing.action == Bind::Action::Native)
			        && existing.name == bind.name && existing.appid == bind.appid);
		});

		if (!taken) {
			qCInfo(logHotkeys) << "Adding default bind" << bind.keys << "for" << bind.name
			                   << "missing from the user keybinds file";
			this->binds.append(bind);
		}
	}
}

void HotkeyManager::updateWatches() {
	QStringList wanted;
	if (!this->mConfigPath.isEmpty()) wanted.append(this->mConfigPath);
	auto defaultPath = this->defaultFilePath();
	if (!defaultPath.isEmpty() && !wanted.contains(defaultPath)) wanted.append(defaultPath);
	for (const auto& userPath: {this->userFilePath(), this->profileFilePath()}) {
		if (userPath.isEmpty()) continue;
		auto userDir = QFileInfo(userPath).absolutePath();
		if (QFileInfo::exists(userDir)) wanted.append(userDir);
		else wanted.append(QFileInfo(userDir).absolutePath());
	}

	auto current = this->watcher.files() + this->watcher.directories();
	for (const auto& path: current) {
		if (!wanted.contains(path)) this->watcher.removePath(path);
	}

	for (const auto& path: wanted) {
		if (!current.contains(path) && QFileInfo::exists(path)) this->watcher.addPath(path);
	}
}

void HotkeyManager::parse(const QByteArray& data, const QString& path) {
	this->binds.clear();
	if (data.isEmpty()) return;

	QJsonParseError parseError {};
	auto document = QJsonDocument::fromJson(data, &parseError);
	if (document.isNull()) {
		qCWarning(logHotkeys) << "Failed to parse" << path << ":" << parseError.errorString() << "at offset"
		                      << parseError.offset;
		return;
	}

	auto list = document.object().value("binds").toArray();

	for (auto i = 0; i < list.size(); i++) {
		auto object = list.at(i).toObject();
		auto bind = Bind();
		auto where = QString("%1 bind %2").arg(path).arg(i);

		bind.keys = object.value("keys").toString();
		bind.description = object.value("description").toString();
		bind.onRelease = object.value("onRelease").toBool();
		bind.repeat = object.value("repeat").toBool();

		auto action = object.value("action").toString();

		QString error;
		if (!parseKeys(bind.keys, bind.combo, error)
		    && (action != "native" || !parseMouseKeys(bind.keys, bind.combo)))
		{
			qCWarning(logHotkeys).noquote() << where << "(" << bind.keys << "):" << error;
			continue;
		}

		if (action == "global") {
			bind.action = Bind::Action::Global;
			parseGlobalName(object, bind);

			if (bind.name.isEmpty()) {
				qCWarning(logHotkeys).noquote() << where << ": global bind without a name";
				continue;
			}
		} else if (action == "dispatch") {
			bind.action = Bind::Action::Dispatch;
			bind.argument = object.value("dispatch").toString();
		} else if (action == "exec") {
			bind.action = Bind::Action::Exec;
			bind.argument = object.value("command").toString();
		} else if (action == "ipc") {
			bind.action = Bind::Action::Ipc;
			bind.name = object.value("target").toString();
			bind.function = object.value("function").toString();

			for (const auto& arg: object.value("args").toArray()) {
				bind.args.append(arg.isString() ? arg.toString() : arg.toVariant().toString());
			}

			if (bind.name.isEmpty() || bind.function.isEmpty()) {
				qCWarning(logHotkeys).noquote() << where << ": ipc bind needs a target and a function";
				continue;
			}
		} else if (action == "key") {
			bind.action = Bind::Action::Key;
			bind.sendVk = keyNameToVk(object.value("key").toString());

			if (bind.sendVk == 0) {
				qCWarning(logHotkeys).noquote() << where << ": unknown key" << object.value("key").toString();
				continue;
			}
		} else if (action == "reload") {
			bind.action = Bind::Action::Reload;
		} else if (action == "native") {
			bind.action = Bind::Action::Native;
			bind.mechanism = Bind::Mechanism::Native;

			auto disabled = object.value("disabled").toObject();
			if (disabled.value("action").toString() == "global") parseGlobalName(disabled, bind);
		} else {
			qCWarning(logHotkeys).noquote() << where << ": unknown action" << action;
			continue;
		}

		if ((bind.action == Bind::Action::Dispatch || bind.action == Bind::Action::Exec)
		    && bind.argument.isEmpty())
		{
			qCWarning(logHotkeys).noquote() << where << ": empty" << action;
			continue;
		}

		this->binds.append(bind);
	}

	qCInfo(logHotkeys) << "Loaded" << this->binds.size() << "binds from" << path;
}

void HotkeyManager::unregisterAll() {
	this->releaseAllGlobals();
	this->releaseTimer.stop();

	for (auto i = 0; i < this->triggers.size(); i++) {
		if (this->triggers.at(i).mechanism == Bind::Mechanism::Hotkey) {
			UnregisterHotKey(this->messageWindow, static_cast<int>(i + 1));
		}
	}

	this->triggers.clear();

	this->serial++;
	KeyboardHook::setSnapshot(nullptr);
}

qsizetype HotkeyManager::addToTrigger(qsizetype index) {
	const auto& bind = this->binds.at(index);
	auto kind = triggerKind(bind);

	for (auto i = 0; i < this->triggers.size(); i++) {
		auto& trigger = this->triggers[i];
		if (trigger.kind != kind || trigger.combo != bind.combo) continue;

		trigger.binds.append(index);
		trigger.repeat |= bind.repeat;
		return i;
	}

	this->triggers.append(Trigger {
	    .kind = kind,
	    .combo = bind.combo,
	    .binds = {index},
	    .repeat = bind.repeat,
	});

	return this->triggers.size() - 1;
}

void HotkeyManager::registerAll() {
	if (this->messageWindow == nullptr) return;

	for (auto i = 0; i < this->binds.size(); i++) {
		const auto& bind = this->binds.at(i);
		if (bind.action == Bind::Action::Native) continue;
		if (this->mPassthrough && (bind.action != Bind::Action::Dispatch || !bind.argument.startsWith("submap")))
			continue;
		this->addToTrigger(i);
	}

	this->registerTriggers();
}

void HotkeyManager::setPassthrough(bool passthrough) {
	if (passthrough == this->mPassthrough) return;
	this->mPassthrough = passthrough;
	WmMirror::instance()->setSuperDragSuspended(passthrough);
	this->unregisterAll();
	this->registerAll();
	emit this->bindsChanged();
	services::notifications::NotificationServer::instance()->notifySend(
	    passthrough ? "Entered Virtual Machine submap" : "Exited Virtual Machine submap",
	    passthrough ? "Keybinds disabled. hit SUPER+ALT+F1 to escape" : "Keybinds re-enabled",
	    {"-a", "Hyprland"}
	);
}

void HotkeyManager::resetTrigger(qsizetype index) {
	auto& trigger = this->triggers[index];

	if (trigger.mechanism == Bind::Mechanism::Hotkey) {
		UnregisterHotKey(this->messageWindow, static_cast<int>(index + 1));
	}

	trigger.mechanism = Bind::Mechanism::None;
	if (trigger.binds.isEmpty()) trigger.down = false;
	trigger.repeat = std::ranges::any_of(trigger.binds, [this](qsizetype bind) {
		return this->binds.at(bind).repeat;
	});
}

void HotkeyManager::relayout() {
	auto moved = QList<qsizetype>();

	for (auto i = 0; i < this->binds.size(); i++) {
		auto& bind = this->binds[i];
		if (!dependsOnLayout(bind.keys)) continue;

		auto combo = KeyCombo();
		auto error = QString();
		if (!parseKeys(bind.keys, combo, error) || combo == bind.combo) continue;

		bind.combo = combo;
		if (bind.action != Bind::Action::Native) moved.append(i);
	}

	if (moved.isEmpty() || this->messageWindow == nullptr) return;

	auto released = QList<QPair<QString, QString>>();

	for (auto index: moved) {
		const auto& bind = this->binds.at(index);
		auto key = qMakePair(bind.appid, bind.name);
		if (bind.action == Bind::Action::Global && this->pressedGlobals.contains(key)) {
			released.append(key);
		}

		for (auto i = 0; i < this->triggers.size(); i++) {
			if (this->triggers[i].binds.removeAll(index) != 0) this->resetTrigger(i);
		}
	}

	for (auto index: moved) this->resetTrigger(this->addToTrigger(index));

	this->registerTriggers();

	for (const auto& [appid, name]: released) this->emitGlobal(appid, name, false);
	emit this->bindsChanged();
}

void HotkeyManager::registerTriggers() {
	auto snapshot = std::make_shared<HookSnapshot>();
	snapshot->serial = this->serial;

	for (auto i = 0; i < this->triggers.size(); i++) {
		auto& trigger = this->triggers[i];
		if (trigger.binds.isEmpty() || trigger.mechanism == Bind::Mechanism::Hotkey) continue;

		const auto altTab = trigger.combo.vk == VK_TAB
		                    && (trigger.combo.mods == ModAlt || trigger.combo.mods == (ModAlt | ModShift));
		auto useHook = trigger.kind != HookTrigger::Combo || (trigger.combo.mods & ModSuper) != 0 || altTab
		               || trigger.combo.vk == VK_SNAPSHOT;

		if (!useHook) {
			auto modifiers = hotkeyModifiers(trigger.combo.mods) | (trigger.repeat ? 0 : MOD_NOREPEAT);
			auto id = static_cast<int>(i + 1);

			if (RegisterHotKey(this->messageWindow, id, modifiers, trigger.combo.vk)) {
				trigger.mechanism = Bind::Mechanism::Hotkey;
			} else {
				qCInfo(logHotkeys) << "RegisterHotKey failed for" << this->binds.at(trigger.binds.first()).keys
				                   << "(error" << GetLastError() << "), using the keyboard hook";
				useHook = true;
			}
		}

		if (useHook) {
			trigger.mechanism = Bind::Mechanism::Hook;
			snapshot->triggers.push_back(HookTrigger {
			    .kind = trigger.kind,
			    .combo = trigger.combo,
			    .id = static_cast<uint32_t>(i),
			});
		}
	}

	if (snapshot->triggers.empty()) {
		KeyboardHook::stop();
		this->hookRunning = false;
	} else {
		KeyboardHook::setSnapshot(snapshot);

		if (!this->hookRunning) {
			KeyboardHook::setDelayObserver([](DWORD time) { qs::windows::noteHookDelay(true, time); });
			this->hookRunning = KeyboardHook::start(this->messageWindow, WM_QS_HOOK_BASE);
			if (this->hookRunning) qCInfo(logHotkeys) << "Keyboard hook installed.";
		}

		if (!this->hookRunning) {
			qCWarning(logHotkeys) << "Failed to install the keyboard hook (error" << GetLastError()
			                      << "), binds with the Windows key are unavailable.";

			for (auto& trigger: this->triggers) {
				if (trigger.mechanism == Bind::Mechanism::Hook) {
					trigger.mechanism = Bind::Mechanism::Unavailable;
				}
			}
		}
	}

	for (const auto& trigger: this->triggers) {
		for (auto index: trigger.binds) this->binds[index].mechanism = trigger.mechanism;
	}
}

bool HotkeyManager::hookActive() const { return this->hookRunning; }

QVariantList HotkeyManager::bindsInfo() const {
	QVariantList list;

	for (const auto& bind: this->binds) {
		QVariantMap map;
		map["keys"] = bind.keys;
		map["action"] = actionName(bind.action);
		map["mechanism"] = mechanismName(bind.mechanism);
		map["description"] = bind.description;
		map["onRelease"] = bind.onRelease;
		map["repeat"] = bind.repeat;

		switch (bind.action) {
		case Bind::Action::Global: map["name"] = bind.appid + ':' + bind.name; break;
		case Bind::Action::Dispatch: map["dispatch"] = bind.argument; break;
		case Bind::Action::Exec: map["command"] = bind.argument; break;
		case Bind::Action::Ipc:
			map["target"] = bind.name;
			map["function"] = bind.function;
			map["args"] = bind.args;
			break;
		default: break;
		}

		list.append(map);
	}

	return list;
}

void HotkeyManager::registerShortcut(QObject* shortcut) {
	if (shortcut == nullptr) return;
	this->shortcuts.removeIf([](const QPointer<QObject>& entry) { return entry.isNull(); });
	if (!this->shortcuts.contains(shortcut)) this->shortcuts.append(shortcut);
}

void HotkeyManager::unregisterShortcut(QObject* shortcut) {
	this->shortcuts.removeIf([shortcut](const QPointer<QObject>& entry) {
		return entry.isNull() || entry == shortcut;
	});
}

void HotkeyManager::triggerGlobal(const QString& name) {
	auto appid = QString("quickshell");
	auto shortcut = name.trimmed();

	if (auto colon = shortcut.indexOf(':'); colon != -1) {
		appid = shortcut.left(colon);
		shortcut = shortcut.mid(colon + 1);
	}

	this->emitGlobal(appid, shortcut, true);
	this->emitGlobal(appid, shortcut, false);
}

void HotkeyManager::triggerGlobal(const QString& name, bool pressed) {
	auto bind = Bind();
	parseGlobalName(QJsonObject {{"name", name.trimmed()}}, bind);
	this->emitGlobal(bind.appid, bind.name, pressed);
}

LRESULT CALLBACK HotkeyManager::messageWindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
	if (msg == WM_HOTKEY) {
		HotkeyManager::instance()->onHotkey(static_cast<int>(wParam));
		return 0;
	}

	if (msg >= WM_QS_HOOK_BASE && msg < WM_QS_HOOK_BASE + HookEventCount) {
		HotkeyManager::instance()->onHookEvent(
		    static_cast<HookEvent>(msg - WM_QS_HOOK_BASE),
		    static_cast<quint32>(wParam),
		    static_cast<quint32>(lParam)
		);

		return 0;
	}

	return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void HotkeyManager::onHotkey(int id) {
	auto index = static_cast<qsizetype>(id) - 1;
	if (index < 0 || index >= this->triggers.size()) return;

	auto& trigger = this->triggers[index];
	if (trigger.mechanism != Bind::Mechanism::Hotkey) return;

	if (trigger.down) {
		this->fire(index, Phase::Repeat);
		return;
	}

	trigger.down = true;
	this->fire(index, Phase::Press);
	if (!this->releaseTimer.isActive()) this->releaseTimer.start();
}

void HotkeyManager::pollReleases() {
	auto anyDown = false;

	for (auto i = 0; i < this->triggers.size(); i++) {
		auto& trigger = this->triggers[i];
		if (!trigger.down || trigger.mechanism != Bind::Mechanism::Hotkey) continue;

		if (isDown(trigger.combo.vk)) {
			anyDown = true;
			continue;
		}

		trigger.down = false;
		this->fire(i, Phase::Release);
	}

	if (!anyDown) this->releaseTimer.stop();
}

void HotkeyManager::onHookEvent(HookEvent event, quint32 triggerId, quint32 serial) {
	if (serial != this->serial || triggerId >= static_cast<quint32>(this->triggers.size())) return;

	auto index = static_cast<qsizetype>(triggerId);

	switch (event) {
	case HookPressed: this->fire(index, Phase::Press); break;
	case HookRepeated: this->fire(index, Phase::Repeat); break;
	case HookReleased: this->fire(index, Phase::Release); break;
	case HookTapped: this->fire(index, Phase::Tap); break;
	default: break;
	}
}

void HotkeyManager::fire(qsizetype trigger, Phase phase) {
	auto indexes = this->triggers.at(trigger).binds;
	auto binds = QList<Bind>();
	for (auto index: indexes) binds.append(this->binds.at(index));

	for (const auto& bind: binds) this->fireBind(bind, phase);
}

void HotkeyManager::fireBind(const Bind& bind, Phase phase) {
	qCDebug(logHotkeys) << "Bind" << bind.keys << actionName(bind.action) << "phase"
	                    << static_cast<int>(phase);

	if (bind.action == Bind::Action::Global) {
		if (phase == Phase::Tap || (bind.onRelease && phase == Phase::Release)) {
			this->emitGlobal(bind.appid, bind.name, true);
			this->emitGlobal(bind.appid, bind.name, false);
		} else if (!bind.onRelease) {
			if (phase == Phase::Press || (phase == Phase::Repeat && bind.repeat)) {
				this->emitGlobal(bind.appid, bind.name, true);
			} else if (phase == Phase::Release) {
				this->emitGlobal(bind.appid, bind.name, false);
			}
		}

		return;
	}

	auto run = false;
	if (phase == Phase::Tap) run = true;
	else if (bind.onRelease) run = phase == Phase::Release;
	else run = phase == Phase::Press || (phase == Phase::Repeat && bind.repeat);

	if (!run) return;

	switch (bind.action) {
	case Bind::Action::Dispatch: this->runDispatch(bind); break;
	case Bind::Action::Exec: this->runExec(bind); break;
	case Bind::Action::Ipc: this->runIpc(bind); break;
	case Bind::Action::Key: KeyboardHook::sendKey(bind.sendVk); break;
	case Bind::Action::Reload: this->runReload(); break;
	case Bind::Action::Lua: WmMirror::instance()->invokeLua(bind.luaFunction); break;
	default: break;
	}
}

void HotkeyManager::emitGlobal(const QString& appid, const QString& name, bool pressed) {
	auto key = qMakePair(appid, name);

	if (pressed) {
		if (!this->pressedGlobals.contains(key)) this->pressedGlobals.append(key);
	} else {
		this->pressedGlobals.removeAll(key);
	}

	auto delivered = false;

	auto shortcuts = this->shortcuts;
	for (const auto& shortcut: shortcuts) {
		if (shortcut.isNull()) continue;
		if (shortcut->property("appid").toString() != appid) continue;
		if (shortcut->property("name").toString() != name) continue;

		QMetaObject::invokeMethod(shortcut.data(), pressed ? "pressed" : "released", Qt::DirectConnection);
		delivered = true;
	}

	if (!delivered && pressed) {
		qCInfo(logHotkeys).noquote() << "No GlobalShortcut is listening for" << appid + ':' + name;
	}
}

void HotkeyManager::releaseAllGlobals() {
	auto pressed = this->pressedGlobals;
	for (const auto& [appid, name]: pressed) this->emitGlobal(appid, name, false);

	for (auto& trigger: this->triggers) trigger.down = false;
}

void HotkeyManager::runDispatch(const Bind& bind) {
	if (bind.argument == QStringLiteral("noop")) return;

	auto* generation = EngineGeneration::currentGeneration();
	if (generation == nullptr || generation->engine == nullptr) {
		qCWarning(logHotkeys) << "No shell generation to dispatch" << bind.argument << "to.";
		return;
	}

	auto* hyprland = generation->engine->singletonInstance<QObject*>("Quickshell.Hyprland", "Hyprland");

	if (hyprland == nullptr) {
		qCWarning(logHotkeys) << "Quickshell.Hyprland is unavailable, can't dispatch" << bind.argument;
		return;
	}

	if (!invokeWithString(hyprland, "dispatch", bind.argument)) {
		qCWarning(logHotkeys) << "Hyprland.dispatch(" << bind.argument << ") could not be called.";
	}
}

namespace {

QString defaultBrowser() {
	wchar_t path[MAX_PATH] {};
	DWORD size = MAX_PATH;
	if (FAILED(AssocQueryStringW(ASSOCF_IS_PROTOCOL, ASSOCSTR_EXECUTABLE, L"https", nullptr, path, &size))) {
		return {};
	}
	return QString::fromWCharArray(path);
}

}

void HotkeyManager::runExec(const Bind& bind) const {
	auto commands = QStringList();

	for (const auto& alternative: bind.argument.split(QStringLiteral(" || "))) {
		auto command = alternative;
		command.replace("%SHELL%", this->shellDir, Qt::CaseInsensitive);
		if (command.contains("%BROWSER%", Qt::CaseInsensitive)) {
			command.replace("%BROWSER%", defaultBrowser(), Qt::CaseInsensitive);
		}

		auto source = command.toStdWString();
		auto size = ExpandEnvironmentStringsW(source.c_str(), nullptr, 0);
		if (size > 0) {
			auto buffer = std::wstring(size, L'\0');
			ExpandEnvironmentStringsW(source.c_str(), buffer.data(), size);
			command = QString::fromWCharArray(buffer.c_str());
		}

		commands.append(command);
	}

	runLauncher([commands, argument = bind.argument]() {
		for (const auto& command: commands) {
			if (tryStartDetached(command)) return;
		}

		qCWarning(logHotkeys) << "Failed to start any alternative of" << argument;
	});
}

void HotkeyManager::runIpc(const Bind& bind) {
	using io::ipc::IpcCallStorage;
	using io::ipc::IpcHandlerRegistry;

	auto* generation = EngineGeneration::currentGeneration();
	if (generation == nullptr) {
		qCWarning(logHotkeys) << "No shell generation for ipc call" << bind.name << bind.function;
		return;
	}

	auto* handler = IpcHandlerRegistry::forGeneration(generation)->findHandler(bind.name);
	if (handler == nullptr) {
		qCWarning(logHotkeys) << "No IpcHandler with target" << bind.name;
		return;
	}

	auto* function = handler->findFunction(bind.function);
	if (function == nullptr) {
		qCWarning(logHotkeys) << "IpcHandler" << bind.name << "has no function" << bind.function
		                      << "(functions need typed arguments and return type)";
		return;
	}

	if (function->argumentTypes.length() != bind.args.length()) {
		qCWarning(logHotkeys) << "Ipc function" << function->toString() << "takes"
		                      << function->argumentTypes.length() << "arguments, got" << bind.args;
		return;
	}

	auto storage = IpcCallStorage(*function);
	for (auto i = 0; i < bind.args.length(); i++) {
		if (!storage.setArgumentStr(i, bind.args.at(i))) {
			qCWarning(logHotkeys) << "Invalid argument" << bind.args.at(i) << "for" << function->toString();
			return;
		}
	}

	function->invoke(handler, storage);
}

void HotkeyManager::runReload() {
	auto* generation = EngineGeneration::currentGeneration();
	if (generation == nullptr || generation->wrapper == nullptr) return;

	auto* wrapper = generation->wrapper;
	QTimer::singleShot(0, wrapper, [wrapper]() { wrapper->reloadGraph(true); });
}

Hotkeys::Hotkeys(QObject* parent): QObject(parent) {
	QObject::connect(HotkeyManager::instance(), &HotkeyManager::bindsChanged, this, &Hotkeys::bindsChanged);
}

Hotkeys* Hotkeys::create(QQmlEngine* engine, QJSEngine* /*jsEngine*/) {
	auto* hotkeys = new Hotkeys(nullptr);

	auto entry = QFileInfo(InstanceInfo::CURRENT.configPath).fileName();
	if (!entry.isEmpty() && entry.compare("shell.qml", Qt::CaseInsensitive) != 0) {
		qCInfo(logHotkeys) << "Not loading binds in" << entry << "(only a config's shell.qml does)";
		return hotkeys;
	}

	if (auto* generation = EngineGeneration::findEngineGeneration(engine)) {
		HotkeyManager::instance()->setShellDir(generation->rootPath.path());
	}

	return hotkeys;
}

QString Hotkeys::configPath() const { return HotkeyManager::instance()->configPath(); }
QVariantList Hotkeys::binds() const { return HotkeyManager::instance()->bindsInfo(); }
bool Hotkeys::hookActive() const { return HotkeyManager::instance()->hookActive(); }

void Hotkeys::registerShortcut(QObject* shortcut) {
	HotkeyManager::instance()->registerShortcut(shortcut);
}

void Hotkeys::unregisterShortcut(QObject* shortcut) {
	HotkeyManager::instance()->unregisterShortcut(shortcut);
}

QString Hotkeys::profile() const { return HotkeyManager::instance()->profile(); }
void Hotkeys::setProfile(const QString& profile) {
	auto* manager = HotkeyManager::instance();
	const auto previous = manager->profile();
	manager->setProfile(profile);
	if (previous != manager->profile()) emit this->profileChanged();
}

void Hotkeys::reload() { HotkeyManager::instance()->reload(); }

} // namespace qs::windows::hotkeys
