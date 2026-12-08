#include <windows.h>
#include <tlhelp32.h>
#include <winternl.h>

#include <algorithm>
#include <cstdio>
#include <cwctype>
#include <optional>
#include <regex>
#include <string>
#include <string_view>
#include <vector>

namespace {

struct Signal {
	const wchar_t* name;
	int number;
};

constexpr Signal SIGNALS[] = {
    {L"HUP", 1}, {L"INT", 2}, {L"QUIT", 3}, {L"KILL", 9}, {L"USR1", 10}, {L"USR2", 12}, {L"TERM", 15},
    {L"CONT", 18}, {L"STOP", 19},
};

std::optional<int> parseSignal(std::wstring_view text) {
	if (text.empty()) return std::nullopt;
	if (std::all_of(text.begin(), text.end(), [](wchar_t c) { return std::iswdigit(c) != 0; })) {
		return std::stoi(std::wstring(text));
	}
	std::wstring upper(text);
	for (auto& c: upper) c = static_cast<wchar_t>(std::towupper(c));
	if (upper.starts_with(L"SIG")) upper.erase(0, 3);
	for (const auto& signal: SIGNALS) {
		if (upper == signal.name) return signal.number;
	}
	return std::nullopt;
}

std::wstring baseName(std::wstring_view path) {
	auto name = std::wstring(path.substr(path.find_last_of(L"\\/") == std::wstring_view::npos ? 0 : path.find_last_of(L"\\/") + 1));
	if (name.size() > 4 && _wcsicmp(name.c_str() + name.size() - 4, L".exe") == 0) name.resize(name.size() - 4);
	return name;
}

std::wstring commandLine(HANDLE process) {
	using Query = NTSTATUS(NTAPI*)(HANDLE, ULONG, PVOID, ULONG, PULONG);
	static auto query = reinterpret_cast<Query>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationProcess"));
	if (query == nullptr) return {};
	constexpr ULONG ProcessCommandLineInformation = 60;
	ULONG size = 0;
	query(process, ProcessCommandLineInformation, nullptr, 0, &size);
	if (size == 0) return {};
	std::vector<BYTE> buffer(size);
	if (query(process, ProcessCommandLineInformation, buffer.data(), size, &size) < 0) return {};
	const auto* text = reinterpret_cast<const UNICODE_STRING*>(buffer.data());
	return std::wstring(text->Buffer, text->Length / sizeof(wchar_t));
}

bool deliver(DWORD pid, int signal) {
	const auto name = L"Local\\Riceport.Signal." + std::to_wstring(pid) + L"." + std::to_wstring(signal);
	if (auto* event = OpenEventW(EVENT_MODIFY_STATE, FALSE, name.c_str())) {
		const auto set = SetEvent(event) != FALSE;
		CloseHandle(event);
		return set;
	}
	if (signal != 1 && signal != 2 && signal != 3 && signal != 9 && signal != 15) return true;
	auto* process = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
	if (process == nullptr) return false;
	const auto killed = TerminateProcess(process, 128 + signal) != FALSE;
	CloseHandle(process);
	return killed;
}

int usage(bool killall) {
	std::fputs(killall ? "usage: killall [-SIGNAL] name...\n" : "usage: pkill [-SIGNAL] [-f] [-x] pattern\n", stderr);
	return 2;
}

}

int wmain(int argc, wchar_t** argv) {
	const auto killall = baseName(argv[0]) == L"killall";
	int signal = 15;
	bool full = false;
	bool exact = killall;
	std::vector<std::wstring> patterns;
	for (int i = 1; i < argc; ++i) {
		const std::wstring_view arg = argv[i];
		if (arg == L"-f" || arg == L"--full") full = true;
		else if (arg == L"-x" || arg == L"--exact") exact = true;
		else if ((arg == L"-s" || arg == L"--signal") && i + 1 < argc) {
			const auto parsed = parseSignal(argv[++i]);
			if (!parsed) return usage(killall);
			signal = *parsed;
		} else if (arg.starts_with(L"--signal=")) {
			const auto parsed = parseSignal(arg.substr(9));
			if (!parsed) return usage(killall);
			signal = *parsed;
		} else if (arg.size() > 1 && arg[0] == L'-' && arg != L"--") {
			const auto parsed = parseSignal(arg.substr(1));
			if (!parsed) return usage(killall);
			signal = *parsed;
		} else if (arg != L"--") {
			patterns.emplace_back(arg);
		}
	}
	if (patterns.empty()) return usage(killall);

	std::vector<std::wregex> expressions;
	for (const auto& pattern: patterns) {
		try {
			expressions.emplace_back(pattern, std::regex::ECMAScript | std::regex::icase);
		} catch (const std::regex_error&) {
			std::fwprintf(stderr, L"%ls: invalid pattern %ls\n", killall ? L"killall" : L"pkill", pattern.c_str());
			return 2;
		}
	}

	auto* snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
	if (snapshot == INVALID_HANDLE_VALUE) return 3;
	const auto self = GetCurrentProcessId();
	DWORD ownSession = 0;
	ProcessIdToSessionId(self, &ownSession);
	PROCESSENTRY32W entry {};
	entry.dwSize = sizeof(entry);
	auto matched = false;
	for (auto more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry)) {
		if (entry.th32ProcessID == self || entry.th32ProcessID == 0) continue;
		DWORD session = 0;
		if (!ProcessIdToSessionId(entry.th32ProcessID, &session) || session != ownSession) continue;
		const auto name = baseName(entry.szExeFile);
		std::wstring subject = name;
		if (full) {
			if (auto* process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID)) {
				const auto line = commandLine(process);
				if (!line.empty()) subject = line;
				CloseHandle(process);
			}
		}
		const auto hit = std::ranges::any_of(expressions, [&](const std::wregex& expression) {
			return exact ? std::regex_match(subject, expression) : std::regex_search(subject, expression);
		});
		if (!hit) continue;
		matched = true;
		deliver(entry.th32ProcessID, signal);
	}
	CloseHandle(snapshot);
	return matched ? 0 : 1;
}
