#include "shell_bridge_impl.hpp"

#include <cstdint>
#include <functional>
#include <utility>

#include <qbytearray.h>
#include <qdir.h>
#include <qhash.h>
#include <qlist.h>
#include <qlogging.h>
#include <qloggingcategory.h>
#include <qset.h>
#include <qstring.h>
#include <qt_windows.h>

#include "desktopentry_backend.hpp"
#include "hotkeys.hpp"
#include "input_mask.hpp"
#include "keyboard_hook.hpp"
#include "layer_order.hpp"
#include "native_corners.hpp"
#include "panel_window.hpp"
#include "screen_zoom.hpp"
#include "shell_bridge.hpp"
#include "util.hpp"

#include <shellapi.h>

namespace qs::windows {

namespace {
Q_LOGGING_CATEGORY(logDispatch, "quickshell.hyprland.dispatch", QtWarningMsg);

std::function<void(const QByteArray&, const QByteArray&)> eventPublisher; // NOLINT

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
	bool sendKey(uint8_t vk) override { return hotkeys::KeyboardHook::sendKey(vk); }

	bool sendChord(uint8_t mods, uint8_t vk, int times) override {
		return hotkeys::KeyboardHook::sendChord(mods, vk, times);
	}

	void noteSuperChord() override { hotkeys::KeyboardHook::noteSuperChord(); }

	void acquireMouseHook() override { InputMaskTracker::instance()->acquireHook(); }
	void releaseMouseHook() override { InputMaskTracker::instance()->releaseHook(); }
	bool mouseHookActive() override { return InputMaskTracker::instance()->hookActive(); }
	DWORD lastPressTime() override { return qs::windows::lastPressTime(); }
	HWND lastPressForeground() override { return qs::windows::lastPressForeground(); }

	QList<HWND> aboveWindowHandles() override { return WinPanelWindow::aboveWindowHandles(); }

	HWND fullscreenBarHandle(HMONITOR monitor) override {
		return WinPanelWindow::fullscreenBarHandle(monitor);
	}

	void prepareFullscreenBarHandoff(HMONITOR monitor) override {
		WinPanelWindow::prepareFullscreenBarHandoff(monitor);
	}

	void finishFullscreenBarHandoff(HMONITOR monitor, bool presenting) override {
		WinPanelWindow::finishFullscreenBarHandoff(monitor, presenting);
	}

	void setDwindleBarAbove(HMONITOR monitor, bool above) override {
		WinPanelWindow::setDwindleBarAbove(monitor, above);
	}

	QList<HWND> raiseDemoted() override { return WinPanelWindow::raiseDemoted(); }
	void restack(const QList<HWND>& hwnds) override { WinPanelWindow::restack(hwnds); }
	void setCoverActive(bool active) override { WinPanelWindow::setCoverActive(active); }
	void setCoverOverPanels(bool active) override { WinPanelWindow::setCoverOverPanels(active); }
	void recheckFullscreenApp() override { WinPanelWindow::recheckFullscreenApp(); }

	void setShellFullscreen(const QSet<HMONITOR>& monitors, const QHash<HMONITOR, HWND>& managed)
	    override {
		WinPanelWindow::setShellFullscreen(monitors, managed);
	}

	bool isCornerWindow(HWND hwnd) override { return NativeScreenCorners::isCornerWindow(hwnd); }
	HWND cornerStackingAnchor() override { return NativeScreenCorners::stackingAnchor(); }

	bool staysAbove(HWND hwnd) override { return layers::staysAbove(hwnd); }
	bool applyLayers(const QList<HWND>& chain) override { return layers::apply(chain); }

	void noteWindowExe(const QString& appId, const QString& exePath) override {
		WindowsDesktopEntryBackend::noteWindowExe(appId, exePath);
	}

	bool isShellWindow(HWND hwnd) override { return isOwnProcessWindow(hwnd); }

	void triggerGlobal(const QString& name) override {
		hotkeys::HotkeyManager::instance()->triggerGlobal(name);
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

	void publishEvent(const QByteArray& name, const QByteArray& data) override {
		if (eventPublisher) eventPublisher(name, data);
	}
};

} // namespace

void installShellBridge() {
	static auto* bridge = new QuickshellBridge();
	ShellBridge::install(bridge);
}

void setEventPublisher(std::function<void(const QByteArray&, const QByteArray&)> publisher) {
	eventPublisher = std::move(publisher);
}

} // namespace qs::windows
