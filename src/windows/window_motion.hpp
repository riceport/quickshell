#pragma once
#include <functional>

#include <dwmapi.h>
#include <qrect.h>
#include <qt_windows.h>

namespace qs::windows {

bool hasWindowBackdrop(HWND hwnd);

class WindowPop {
public:
	static void popIn(HWND hwnd);
	static int popOut(HWND hwnd);
	static void start(HWND hwnd, bool in);
	static bool closeOut(HWND hwnd, const std::function<void()>& close);
	static void popInAt(HWND hwnd, const QRect& frame, const std::function<void()>& land);
};

} // namespace qs::windows
