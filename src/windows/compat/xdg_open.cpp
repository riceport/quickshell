#include <windows.h>
#include <shellapi.h>
#include <shlwapi.h>

#include <algorithm>
#include <cstdio>
#include <string>
#include <string_view>

namespace {

bool letter(wchar_t ch) {
	return (ch >= L'a' && ch <= L'z') || (ch >= L'A' && ch <= L'Z');
}

std::wstring environment(const wchar_t* name) {
	const auto size = GetEnvironmentVariableW(name, nullptr, 0);
	if (!size) return {};
	std::wstring value(size, L'\0');
	const auto written = GetEnvironmentVariableW(name, value.data(), size);
	if (!written || written >= size) return {};
	value.resize(written);
	return value;
}

bool isUri(std::wstring_view target) {
	const auto colon = target.find(L':');
	if (colon < 2 || colon == target.npos || !letter(target.front())) return false;
	return std::all_of(target.begin() + 1, target.begin() + colon, [](auto ch) {
		return letter(ch) || (ch >= L'0' && ch <= L'9') || ch == L'+' || ch == L'.' || ch == L'-';
	});
}

std::wstring localPath(std::wstring target) {
	if (target.starts_with(L"file:")) {
		std::wstring path(32768, L'\0');
		auto size = static_cast<DWORD>(path.size());
		if (FAILED(PathCreateFromUrlW(target.c_str(), path.data(), &size, 0))) return {};
		path.resize(size);
		return path;
	}
	if (target.starts_with(L'/') && !target.starts_with(L"//")) {
		if (target.size() >= 3 && letter(target[1]) && target[2] == L':') target.erase(0, 1);
		else if (target.size() >= 2 && letter(target[1]) && (target.size() == 2 || target[2] == L'/')) {
			target = std::wstring(1, target[1]) + L":/" + target.substr(std::min<size_t>(3, target.size()));
		} else {
			auto root = environment(L"RICEPORT_ROOT");
			if (root.empty()) {
				root = environment(L"LOCALAPPDATA");
				if (root.empty()) return {};
				root += L"/Riceport/root";
			}
			target.insert(0, root);
		}
	}
	std::replace(target.begin(), target.end(), L'/', L'\\');
	return target;
}

}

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
