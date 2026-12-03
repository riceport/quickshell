#include "shell_bridge_impl.hpp"

#include <cstdint>
#include <utility>

#include <qbytearray.h>
#include <qdir.h>
#include <qhash.h>
#include <qlist.h>
#include <qlogging.h>
#include <qloggingcategory.h>
#include <qprocess.h>
#include <qset.h>
#include <qstring.h>
#include <qt_windows.h>

#include "runtime.hpp"
#include "desktopentry_backend.hpp"
#include "hotkeys.hpp"
#include "input_mask.hpp"
#include "screen_zoom.hpp"
#include "shell_bridge.hpp"
#include "util.hpp"

#include <shellapi.h>

namespace qs::windows {

namespace {

namespace runtime = riceport::runtime;
Q_LOGGING_CATEGORY(logDispatch, "quickshell.hyprland.dispatch", QtWarningMsg);

void launchCommandLine(const QString& line) {
	auto commandLine = line.toStdWString();
	auto home = QDir::toNativeSeparators(QDir::homePath()).toStdWString();

	STARTUPINFOW startup {};
	startup.cb = sizeof(startup);
	PROCESS_INFORMATION process {};

	auto ok = CreateProcessW(
	    nullptr,
	    commandLine.data(),
	    nullptr,
	    nullptr,
	    FALSE,
	    CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP | CREATE_UNICODE_ENVIRONMENT,
	    nullptr,
	    home.c_str(),
	    &startup,
	    &process
	);

	if (ok) {
		CloseHandle(process.hProcess);
		CloseHandle(process.hThread);
		return;
	}

	QString file;
	QString params;

	if (line.startsWith('"')) {
		auto end = line.indexOf('"', 1);
		file = line.mid(1, end - 1);
		if (end != -1) params = line.mid(end + 1).trimmed();
	} else {
		auto space = line.indexOf(' ');
		file = space == -1 ? line : line.left(space);
		if (space != -1) params = line.mid(space + 1).trimmed();
	}

	auto wfile = file.toStdWString();
	auto wparams = params.toStdWString();

	auto result = ShellExecuteW(
	    nullptr,
	    L"open",
	    wfile.c_str(),
	    params.isEmpty() ? nullptr : wparams.c_str(),
	    home.c_str(),
	    SW_SHOWNORMAL
	);

	if (reinterpret_cast<INT_PTR>(result) <= 32) {
		qCWarning(logDispatch) << "exec failed for" << line << "error"
		                       << reinterpret_cast<INT_PTR>(result);
	}
}

class QuickshellBridge: public ShellBridge {
public:

	void noteWindowExe(const QString& appId, const QString& exePath) override {
		WindowsDesktopEntryBackend::noteWindowExe(appId, exePath);
	}

	void noteWindowClass(const QString& linuxClass, const QString& appId, const QString& exePath) override {
		WindowsDesktopEntryBackend::noteWindowClass(linuxClass, appId, exePath);
	}

	bool isShellWindow(HWND hwnd) override { return isOwnProcessWindow(hwnd); }

	void triggerGlobal(const QString& name) override {
		hotkeys::HotkeyManager::instance()->triggerGlobal(name);
	}

	void globalKey(const QString& name, bool pressed) override {
		hotkeys::HotkeyManager::instance()->triggerGlobal(name, pressed);
	}

	void exec(const QString& commandLine) override {
		runLauncher([commandLine]() { launchCommandLine(commandLine); });
	}

	void screenZoom(const QString& action) override {
		if (action == "in" || action == "out") adjustScreenZoom(action == "in");
		else if (action == "reset") resetScreenZoom();
	}

	void submap(const QString& name) override {
		auto* hotkeys = hotkeys::HotkeyManager::instance();
		hotkeys->setPassthrough(name.trimmed() != "reset" && !hotkeys->passthrough());
	}

	void publishEvent(const QByteArray& /*name*/, const QByteArray& /*data*/) override {}

	void spawn(const QString& command, const QHash<QString, QString>& environment, bool session) override {
		QProcess process;
		runtime::prepareShellCommand(process, command, environment);
		if (!runtime::spawn(process, session)) qCWarning(logDispatch) << "Could not start" << command;
	}

	int run(const QString& command, const QHash<QString, QString>& environment) override {
		return runtime::run(command, environment);
	}

	QString environmentValue(const QString& name) override { return runtime::environmentValue(name); }
};

} // namespace

void installShellBridge() {
	static auto* bridge = new QuickshellBridge();
	ShellBridge::install(bridge);
}

} // namespace qs::windows
