#include "plugin_paths.hpp"

#include <array>
#include <cstring>

#include <qdir.h>
#include <qstandardpaths.h>
#include <qstring.h>
#include <qt_windows.h>
#include <tlhelp32.h>
#include <winternl.h>

#include "linux_standardpaths.hpp"
#include "runtime.hpp"

namespace qs::windows {

namespace {

QString linuxWritableLocation(QStandardPaths::StandardLocation type) {
	const auto all = LinuxStandardPaths::locations(static_cast<int>(type));
	return all.isEmpty() ? QString() : all.first();
}

QString linuxHomePath() {
	return QDir::fromNativeSeparators(riceport::runtime::environmentValue(QStringLiteral("HOME")));
}

struct Redirect {
	const char* name;
	void* original;
	void* replacement;
};

std::array<Redirect, 2> redirects {{
    {"?writableLocation@QStandardPaths@@SA?AVQString@@W4StandardLocation@1@@Z", nullptr,
     reinterpret_cast<void*>(&linuxWritableLocation)},
    {"?homePath@QDir@@SA?AVQString@@XZ", nullptr, reinterpret_cast<void*>(&linuxHomePath)},
}};

std::wstring dotRoot;

bool fromDots(const wchar_t* path, size_t length) {
	if (dotRoot.empty() || length < dotRoot.size()) return false;
	return _wcsnicmp(path, dotRoot.c_str(), dotRoot.size()) == 0;
}

void patchImports(HMODULE module) {
	auto* base = reinterpret_cast<BYTE*>(module);
	const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
	if (dos->e_magic != IMAGE_DOS_SIGNATURE) return;
	const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
	const auto& directory = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
	if (directory.VirtualAddress == 0) return;
	for (auto* import = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + directory.VirtualAddress); import->Name != 0; ++import) {
		if (_stricmp(reinterpret_cast<const char*>(base + import->Name), "Qt6Core.dll") != 0) continue;
		for (auto* slot = reinterpret_cast<IMAGE_THUNK_DATA*>(base + import->FirstThunk); slot->u1.Function != 0; ++slot) {
			for (const auto& redirect: redirects) {
				if (redirect.original == nullptr || reinterpret_cast<void*>(slot->u1.Function) != redirect.original) continue;
				DWORD protection = 0;
				if (!VirtualProtect(&slot->u1.Function, sizeof(slot->u1.Function), PAGE_READWRITE, &protection)) continue;
				slot->u1.Function = reinterpret_cast<ULONG_PTR>(redirect.replacement);
				VirtualProtect(&slot->u1.Function, sizeof(slot->u1.Function), protection, &protection);
			}
		}
	}
}

struct DllNotificationData {
	ULONG flags;
	const UNICODE_STRING* fullDllName;
	const UNICODE_STRING* baseDllName;
	PVOID dllBase;
	ULONG sizeOfImage;
};

constexpr ULONG DllLoaded = 1;

using DllNotification = VOID(CALLBACK*)(ULONG, const DllNotificationData*, PVOID);
using RegisterDllNotification = LONG(NTAPI*)(ULONG, DllNotification, PVOID, PVOID*);

VOID CALLBACK onDllNotification(ULONG reason, const DllNotificationData* data, PVOID /*context*/) {
	if (reason != DllLoaded || data == nullptr || data->fullDllName == nullptr) return;
	const auto* name = data->fullDllName;
	if (fromDots(name->Buffer, name->Length / sizeof(wchar_t))) patchImports(static_cast<HMODULE>(data->dllBase));
}

} // namespace

void redirectDotPluginPaths() {
	if (!riceport::runtime::isLinuxShell() || !dotRoot.empty()) return;
	auto* core = GetModuleHandleW(L"Qt6Core.dll");
	if (core == nullptr) return;
	for (auto& redirect: redirects) redirect.original = reinterpret_cast<void*>(GetProcAddress(core, redirect.name));

	dotRoot = QDir::toNativeSeparators(riceport::runtime::linuxRoot() + u'/').toStdWString();

	auto* snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
	if (snapshot != INVALID_HANDLE_VALUE) {
		MODULEENTRY32W entry {};
		entry.dwSize = sizeof(entry);
		for (auto more = Module32FirstW(snapshot, &entry); more; more = Module32NextW(snapshot, &entry)) {
			if (fromDots(entry.szExePath, wcslen(entry.szExePath))) patchImports(entry.hModule);
		}
		CloseHandle(snapshot);
	}

	auto* ntdll = GetModuleHandleW(L"ntdll.dll");
	auto registerNotification = ntdll == nullptr ? nullptr
	    : reinterpret_cast<RegisterDllNotification>(GetProcAddress(ntdll, "LdrRegisterDllNotification"));
	if (registerNotification == nullptr) return;
	PVOID cookie = nullptr;
	registerNotification(0, &onDllNotification, nullptr, &cookie);
}

} // namespace qs::windows
