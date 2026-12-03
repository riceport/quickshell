#include <windows.h>
#include <shellapi.h>
#include <shlwapi.h>

#include <algorithm>
#include <cstdio>
#include <string>
#include <string_view>

#include "linux_path.hpp"

using namespace riceport::compat;

int wmain(int argc, wchar_t** argv) {
	if (argc == 2 && std::wstring_view(argv[1]) == L"--help") {
		std::puts("Usage: xdg-open FILE | URL");
		return 0;
	}
	const int index = argc > 1 && std::wstring_view(argv[1]) == L"--" ? 2 : 1;
	if (argc != index + 1 || argv[index][0] == L'\0') {
		std::fputs("xdg-open: expected one file or URL\n", stderr);
		return 1;
	}
	std::wstring target = argv[index];
	if (!isUri(target) || target.starts_with(L"file:")) {
		target = localPath(std::move(target));
		if (target.empty() || GetFileAttributesW(target.c_str()) == INVALID_FILE_ATTRIBUTES) {
			std::fputs("xdg-open: file does not exist\n", stderr);
			return 2;
		}
	}

	SHELLEXECUTEINFOW info {};
	info.cbSize = sizeof(info);
	info.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC;
	info.lpVerb = L"open";
	info.lpFile = target.c_str();
	info.nShow = SW_SHOWNORMAL;
	if (ShellExecuteExW(&info)) return 0;
	std::fprintf(stderr, "xdg-open: Windows could not open the target (error %lu)\n", GetLastError());
	return 4;
}
