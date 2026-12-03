#include <windows.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cstdio>
#include <string_view>
#include <vector>

namespace {

std::wstring_view processName(std::wstring_view name) {
	auto separator = name.find_last_of(L"/\\");
	if (separator != std::wstring_view::npos) name.remove_prefix(separator + 1);
	if (name.size() >= 4 && _wcsnicmp(name.data() + name.size() - 4, L".exe", 4) == 0) {
		name.remove_suffix(4);
	}
	return name;
}

}

int wmain(int argc, wchar_t** argv) {
	bool single = false;
	bool options = true;
	std::vector<std::wstring_view> names;
	for (int i = 1; i < argc; ++i) {
		const std::wstring_view arg = argv[i];
		if (options && arg == L"--") options = false;
		else if (options && (arg == L"-s" || arg == L"--single-shot")) single = true;
		else if (options && (arg == L"-h" || arg == L"--help")) {
			std::puts("Usage: pidof [-s] PROGRAM [PROGRAM ...]");
			return 0;
		} else if (options && arg.starts_with(L'-')) {
			std::fputs("pidof: unsupported option\n", stderr);
			return 1;
		} else names.push_back(processName(arg));
	}
	if (names.empty()) return 1;

	DWORD ownSession = 0;
	if (!ProcessIdToSessionId(GetCurrentProcessId(), &ownSession)) return 1;
	const auto snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
	if (snapshot == INVALID_HANDLE_VALUE) return 1;

	std::vector<DWORD> matches;
	PROCESSENTRY32W entry {};
	entry.dwSize = sizeof(entry);
	for (auto found = Process32FirstW(snapshot, &entry); found; found = Process32NextW(snapshot, &entry)) {
		const auto candidate = processName(entry.szExeFile);
		if (candidate.empty() || !std::ranges::any_of(names, [candidate](std::wstring_view name) {
			    return name.size() == candidate.size() && _wcsnicmp(name.data(), candidate.data(), name.size()) == 0;
		    })) continue;
		DWORD session = 0;
		if (ProcessIdToSessionId(entry.th32ProcessID, &session) && session == ownSession) {
			matches.push_back(entry.th32ProcessID);
		}
	}
	CloseHandle(snapshot);
	if (matches.empty()) return 1;

	std::ranges::sort(matches, std::greater<>());
	if (single) matches.resize(1);
	for (size_t i = 0; i < matches.size(); ++i) {
		std::printf("%s%lu", i == 0 ? "" : " ", static_cast<unsigned long>(matches[i]));
	}
	std::putchar('\n');
	return 0;
}
