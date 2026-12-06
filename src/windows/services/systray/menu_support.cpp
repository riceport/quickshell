#include "menu_support.hpp"

#include <algorithm>
#include <cstring>

#include <qt_windows.h>
#include <delayimp.h>
#include <psapi.h>

#include <qdir.h>
#include <qfile.h>
#include <qfileinfo.h>
#include <qhash.h>
#include <qset.h>
#include <qstring.h>
#include <qstringlist.h>

#include "../../../core/paths.hpp"

namespace qs::windows::services::systray {

namespace {

constexpr const char* MENU_FUNCTIONS[] = {"TrackPopupMenu", "TrackPopupMenuEx"};
constexpr DWORD MAX_MODULES = 1024;

class MappedImage {
public:
	explicit MappedImage(const QString& path) {
		this->module = LoadLibraryExW(
		    reinterpret_cast<LPCWSTR>(path.utf16()), // NOLINT
		    nullptr,
		    LOAD_LIBRARY_AS_IMAGE_RESOURCE | LOAD_LIBRARY_AS_DATAFILE
		);
		if (this->module == nullptr) return;
		this->base = reinterpret_cast<const BYTE*>(reinterpret_cast<ULONG_PTR>(this->module) & ~ULONG_PTR(3)); // NOLINT
		const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(this->base); // NOLINT
		if (dos->e_magic != IMAGE_DOS_SIGNATURE) return;
		const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(this->base + dos->e_lfanew); // NOLINT
		if (nt->Signature != IMAGE_NT_SIGNATURE) return;
		this->wide = nt->OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC;
		const auto* nt64 = reinterpret_cast<const IMAGE_NT_HEADERS64*>(nt); // NOLINT
		const auto* directories = this->wide ? nt64->OptionalHeader.DataDirectory : nt->OptionalHeader.DataDirectory;
		const auto count = this->wide ? nt64->OptionalHeader.NumberOfRvaAndSizes : nt->OptionalHeader.NumberOfRvaAndSizes;
		if (count > IMAGE_DIRECTORY_ENTRY_IMPORT) this->imports = directories[IMAGE_DIRECTORY_ENTRY_IMPORT];
		if (count > IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT) {
			this->delayImports = directories[IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT];
		}
		this->valid = true;
	}

	~MappedImage() {
		if (this->module != nullptr) FreeLibrary(this->module);
	}

	MappedImage(const MappedImage&) = delete;
	MappedImage& operator=(const MappedImage&) = delete;
	MappedImage(MappedImage&&) = delete;
	MappedImage& operator=(MappedImage&&) = delete;

	[[nodiscard]] bool importsMenus() const {
		if (!this->valid) return false;

		if (this->imports.VirtualAddress != 0) {
			const auto* descriptor =
			    reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(this->at(this->imports.VirtualAddress)); // NOLINT
			for (; descriptor->Name != 0; descriptor++) {
				if (!this->isUser32(descriptor->Name)) continue;
				const auto names = descriptor->OriginalFirstThunk != 0 ? descriptor->OriginalFirstThunk
				                                                       : descriptor->FirstThunk;
				if (this->namesMenu(names)) return true;
			}
		}

		if (this->delayImports.VirtualAddress != 0) {
			const auto* descriptor =
			    reinterpret_cast<const ImgDelayDescr*>(this->at(this->delayImports.VirtualAddress)); // NOLINT
			for (; descriptor->rvaDLLName != 0; descriptor++) {
				if ((descriptor->grAttrs & dlattrRva) == 0) continue;
				if (!this->isUser32(descriptor->rvaDLLName)) continue;
				if (this->namesMenu(descriptor->rvaINT)) return true;
			}
		}

		return false;
	}

private:
	[[nodiscard]] const BYTE* at(DWORD rva) const { return this->base + rva; }

	[[nodiscard]] bool isUser32(DWORD rva) const {
		return _stricmp(reinterpret_cast<const char*>(this->at(rva)), "user32.dll") == 0; // NOLINT
	}

	[[nodiscard]] bool namesMenu(DWORD thunks) const {
		if (thunks == 0) return false;
		for (size_t i = 0;; i++) {
			ULONGLONG thunk = 0;
			bool ordinal = false;
			if (this->wide) {
				thunk = reinterpret_cast<const ULONGLONG*>(this->at(thunks))[i]; // NOLINT
				ordinal = (thunk & IMAGE_ORDINAL_FLAG64) != 0;
			} else {
				thunk = reinterpret_cast<const DWORD*>(this->at(thunks))[i]; // NOLINT
				ordinal = (thunk & IMAGE_ORDINAL_FLAG32) != 0;
			}
			if (thunk == 0) return false;
			if (ordinal) continue;
			const auto* byName =
			    reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(this->at(static_cast<DWORD>(thunk))); // NOLINT
			for (const auto* name: MENU_FUNCTIONS) {
				if (std::strcmp(reinterpret_cast<const char*>(byName->Name), name) == 0) return true; // NOLINT
			}
		}
	}

	HMODULE module = nullptr;
	const BYTE* base = nullptr;
	bool wide = false;
	bool valid = false;
	IMAGE_DATA_DIRECTORY imports {};
	IMAGE_DATA_DIRECTORY delayImports {};
};

QString key(const QString& exePath) { return QDir::toNativeSeparators(exePath).toLower(); }

QString learnedFile() {
	const auto root = QsPaths::windowsRoot();
	if (root.isEmpty()) return {};
	return root + QStringLiteral("/State/tray-without-menu.txt");
}

QSet<QString>& learned() {
	static auto loaded = false;
	static QSet<QString> exes;
	if (!loaded) {
		loaded = true;
		QFile file(learnedFile());
		if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
			for (const auto& line: QString::fromUtf8(file.readAll()).split(u'\n', Qt::SkipEmptyParts)) {
				exes.insert(line.trimmed());
			}
		}
	}
	return exes;
}

} // namespace

bool importsWindowsMenus(const QString& exePath) {
	static QHash<QString, bool> cache;
	const auto id = key(exePath);
	if (id.isEmpty()) return false;
	auto found = cache.constFind(id);
	if (found != cache.cend()) return found.value();
	const auto result = MappedImage(exePath).importsMenus();
	cache.insert(id, result);
	return result;
}

bool isElectronApp(const QString& exePath) {
	const auto dir = QFileInfo(exePath).absoluteDir();
	return dir.exists(QStringLiteral("resources/app.asar")) || dir.exists(QStringLiteral("electron_wer.dll"))
	    || dir.exists(QStringLiteral("LICENSE.electron.txt"));
}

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

bool knownWithoutMenu(const QString& exePath) { return learned().contains(key(exePath)); }

void rememberWithoutMenu(const QString& exePath) {
	const auto id = key(exePath);
	if (id.isEmpty() || learned().contains(id)) return;
	learned().insert(id);

	const auto path = learnedFile();
	if (path.isEmpty()) return;
	QDir().mkpath(QFileInfo(path).absolutePath());
	QFile file(path);
	if (file.open(QIODevice::Append | QIODevice::Text)) file.write((id + u'\n').toUtf8());
}

} // namespace qs::windows::services::systray
