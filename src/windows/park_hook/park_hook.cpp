#include <windows.h>
#include <commctrl.h>

#include <cwchar>

#include "game_rules.hpp"
#include "park_rules.hpp"

constexpr int MAX_EXCLUDED = 64;
constexpr int MAX_NAME = 64;

#pragma section(".qsshared", read, write, shared)
__declspec(allocate(".qsshared")) volatile LONG gEnabled = 0;                      // NOLINT
__declspec(allocate(".qsshared")) volatile DWORD gShellPid = 0;                    // NOLINT
__declspec(allocate(".qsshared")) volatile LONG gExcludedCount = 0;                // NOLINT
__declspec(allocate(".qsshared")) wchar_t gExcluded[MAX_EXCLUDED][MAX_NAME] = {}; // NOLINT

namespace {

constexpr const wchar_t* PROP_PARKED = L"qs.parked";
constexpr const wchar_t* PROP_X = L"qs.px";
constexpr const wchar_t* PROP_Y = L"qs.py";
constexpr const wchar_t* PROP_SET = L"qs.pset";
constexpr const wchar_t* PROP_NO_MINIMUM = L"qs.nomin";
constexpr UINT_PTR SUBCLASS_ID = 0x71737061;
constexpr DWORD GIVE_UP_MS = 5000;

enum class Here : LONG { Unknown, Active, Inert };
volatile LONG gHere = static_cast<LONG>(Here::Unknown); // NOLINT

bool excludedByUser(const wchar_t* name) {
	const auto count = InterlockedCompareExchange(&gExcludedCount, 0, 0);
	for (LONG i = 0; i < count && i < MAX_EXCLUDED; i++) {
		if (_wcsicmp(gExcluded[i], name) == 0) return true;
	}
	return false;
}

bool inertHere() {
	auto here = static_cast<Here>(InterlockedCompareExchange(&gHere, 0, 0));
	if (here == Here::Unknown) {
		wchar_t path[MAX_PATH * 2] {};
		const auto length = GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path)));
		const auto inert = GetCurrentProcessId() == gShellPid || length == 0
		                || qs::windows::games::inGameLibrary(path)
		                || excludedByUser(qs::windows::games::fileName(path))
		                || qs::windows::games::knownToGameBar(path);
		here = inert ? Here::Inert : Here::Active;
		InterlockedExchange(&gHere, static_cast<LONG>(here));
	}
	return here == Here::Inert;
}

int parkedTop() { return GetSystemMetrics(SM_YVIRTUALSCREEN) + GetSystemMetrics(SM_CYVIRTUALSCREEN) + 100; }

bool qualifies(HWND hwnd) { return qs::windows::parking::parkable(hwnd); }

void remember(HWND hwnd, int x, int y) {
	SetPropW(hwnd, PROP_X, reinterpret_cast<HANDLE>(static_cast<INT_PTR>(x))); // NOLINT
	SetPropW(hwnd, PROP_Y, reinterpret_cast<HANDLE>(static_cast<INT_PTR>(y))); // NOLINT
	SetPropW(hwnd, PROP_SET, reinterpret_cast<HANDLE>(1));                      // NOLINT
}

void forget(HWND hwnd) {
	RemovePropW(hwnd, PROP_PARKED);
	RemovePropW(hwnd, PROP_X);
	RemovePropW(hwnd, PROP_Y);
	RemovePropW(hwnd, PROP_SET);
}

void park(HWND hwnd, int x) {
	SetWindowPos(hwnd, nullptr, x, parkedTop(), 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

bool givenUp(HWND hwnd, ULONG_PTR parkedAt) {
	if (GetTickCount() - static_cast<DWORD>(parkedAt) <= GIVE_UP_MS) return false;
	forget(hwnd);
	return true;
}

LRESULT CALLBACK subclassProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR /*data*/) {
	if (message == WM_NCDESTROY) {
		RemoveWindowSubclass(hwnd, &subclassProc, id);
		return DefSubclassProc(hwnd, message, wParam, lParam);
	}
	const auto result = DefSubclassProc(hwnd, message, wParam, lParam);
	if (message == WM_GETMINMAXINFO && lParam != 0 && GetPropW(hwnd, PROP_NO_MINIMUM) != nullptr) {
		reinterpret_cast<MINMAXINFO*>(lParam)->ptMinTrackSize = {1, 1}; // NOLINT
	}
	return result;
}

void pinHere() {
	static volatile LONG pinned = 0;
	if (InterlockedExchange(&pinned, 1) != 0) return;
	HMODULE self = nullptr;
	GetModuleHandleExW(
	    GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
	    reinterpret_cast<LPCWSTR>(&subclassProc), // NOLINT
	    &self
	);
}

void subclass(HWND hwnd) {
	DWORD_PTR data = 0;
	if (GetAncestor(hwnd, GA_ROOT) != hwnd || GetWindowSubclass(hwnd, &subclassProc, SUBCLASS_ID, &data)) return;
	const auto style = GetWindowLongPtrW(hwnd, GWL_STYLE);
	if ((style & WS_THICKFRAME) == 0 || (style & WS_CHILD) != 0) return;
	pinHere();
	SetWindowSubclass(hwnd, &subclassProc, SUBCLASS_ID, 0);
}

void keepTileSize(HWND hwnd, WINDOWPOS* pos) {
	if ((pos->flags & SWP_NOSIZE) != 0 || InSendMessage() != FALSE || GetPropW(hwnd, PROP_NO_MINIMUM) == nullptr) return;
	if (IsZoomed(hwnd) != FALSE || IsIconic(hwnd) != FALSE) return;
	const auto width = static_cast<int>(reinterpret_cast<INT_PTR>(GetPropW(hwnd, L"qs.tw")));  // NOLINT
	const auto height = static_cast<int>(reinterpret_cast<INT_PTR>(GetPropW(hwnd, L"qs.th"))); // NOLINT
	if (width <= 0 || height <= 0 || (pos->cx <= width + 2 && pos->cy <= height + 2)) return;
	MONITORINFO info {.cbSize = sizeof(MONITORINFO)};
	if (GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &info)
	    && pos->cx >= info.rcMonitor.right - info.rcMonitor.left && pos->cy >= info.rcMonitor.bottom - info.rcMonitor.top)
		return;
	pos->flags |= SWP_NOSIZE;
}

void onPosChanging(HWND hwnd, const WINDOWPOS* pos) {
	if ((pos->flags & SWP_SHOWWINDOW) == 0 || IsWindowVisible(hwnd)) return;
	if (GetPropW(hwnd, PROP_PARKED) != nullptr || !qualifies(hwnd)) return;

	RECT rect {};
	GetWindowRect(hwnd, &rect);
	auto x = (pos->flags & SWP_NOMOVE) == 0 ? pos->x : rect.left;
	auto y = (pos->flags & SWP_NOMOVE) == 0 ? pos->y : rect.top;
	SetPropW(hwnd, PROP_PARKED, reinterpret_cast<HANDLE>(static_cast<ULONG_PTR>(GetTickCount() | 1))); // NOLINT
	if (y < parkedTop() - 50) remember(hwnd, x, y);
	park(hwnd, x);
}

void onPosChanged(HWND hwnd, const WINDOWPOS* pos) {
	if ((pos->flags & SWP_NOMOVE) != 0) return;
	auto parkedAt = reinterpret_cast<ULONG_PTR>(GetPropW(hwnd, PROP_PARKED)); // NOLINT
	if (parkedAt == 0 || givenUp(hwnd, parkedAt)) return;
	if (pos->y >= parkedTop() - 50) return;
	remember(hwnd, pos->x, pos->y);
	park(hwnd, pos->x);
}

} // namespace

extern "C" {

__declspec(dllexport) LRESULT CALLBACK qsParkCallWndProc(int code, WPARAM wParam, LPARAM lParam) {
	if (code == HC_ACTION && !inertHere()) {
		const auto* cwp = reinterpret_cast<const CWPSTRUCT*>(lParam); // NOLINT
		if (cwp->message == WM_GETMINMAXINFO || cwp->message == WM_WINDOWPOSCHANGING) subclass(cwp->hwnd);
		if (cwp->message == WM_WINDOWPOSCHANGING && cwp->lParam != 0) {
			keepTileSize(cwp->hwnd, reinterpret_cast<WINDOWPOS*>(cwp->lParam)); // NOLINT
		}
		if (gEnabled != 0 && cwp->lParam != 0) {
			const auto* pos = reinterpret_cast<const WINDOWPOS*>(cwp->lParam); // NOLINT
			if (cwp->message == WM_WINDOWPOSCHANGING) onPosChanging(cwp->hwnd, pos);
			else if (cwp->message == WM_WINDOWPOSCHANGED) onPosChanged(cwp->hwnd, pos);
		}
	}
	return CallNextHookEx(nullptr, code, wParam, lParam);
}

__declspec(dllexport) void qsParkSetEnabled(BOOL enabled, DWORD shellPid) {
	gShellPid = shellPid;
	InterlockedExchange(&gEnabled, enabled != FALSE ? 1 : 0);
}

__declspec(dllexport) void qsParkSetExcluded(const wchar_t* const* names, int count) {
	InterlockedExchange(&gExcludedCount, 0);
	auto stored = 0;
	for (auto i = 0; i < count && stored < MAX_EXCLUDED; i++) {
		if (names[i] == nullptr || std::wcslen(names[i]) >= MAX_NAME) continue;
		wcscpy_s(gExcluded[stored], MAX_NAME, names[i]);
		stored++;
	}
	InterlockedExchange(&gExcludedCount, stored);
}

} // extern "C"

BOOL WINAPI DllMain(HINSTANCE /*instance*/, DWORD /*reason*/, LPVOID /*reserved*/) { return TRUE; }
