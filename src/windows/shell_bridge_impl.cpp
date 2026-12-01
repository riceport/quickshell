#include "shell_bridge_impl.hpp"

#include <cstdint>

#include <qhash.h>
#include <qlist.h>
#include <qset.h>
#include <qstring.h>
#include <qt_windows.h>

#include "desktopentry_backend.hpp"
#include "input_mask.hpp"
#include "keyboard_hook.hpp"
#include "layer_order.hpp"
#include "native_corners.hpp"
#include "panel_window.hpp"
#include "shell_bridge.hpp"

namespace qs::windows {

namespace {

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
};

} // namespace

void installShellBridge() {
	static auto* bridge = new QuickshellBridge();
	ShellBridge::install(bridge);
}

} // namespace qs::windows
