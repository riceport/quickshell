#include "menu_support.hpp"

#include <algorithm>

#include <qt_windows.h>
#include <psapi.h>

namespace qs::windows::services::systray {

namespace {

constexpr DWORD MAX_MODULES = 1024;

} // namespace

bool parkHookLoadedIn(DWORD pid) {
	auto* process = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pid);
	if (process == nullptr) return false;

	HMODULE modules[MAX_MODULES] {};
	DWORD needed = 0;
	auto loaded = false;
	if (EnumProcessModulesEx(process, modules, sizeof(modules), &needed, LIST_MODULES_ALL)) {
		const auto count = std::min<DWORD>(needed / sizeof(HMODULE), MAX_MODULES);
		for (DWORD i = 0; i < count && !loaded; i++) {
			wchar_t name[MAX_PATH] {};
			if (GetModuleBaseNameW(process, modules[i], name, MAX_PATH) == 0) continue;
			loaded = _wcsnicmp(name, L"qs-window-park-", 15) == 0;
		}
	}

	CloseHandle(process);
	return loaded;
}

} // namespace qs::windows::services::systray