#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <tlhelp32.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

#include "linux_path.hpp"

using namespace riceport::compat;

namespace {

enum class Role {
	Unknown,
	Terminal,
	Files,
	Browser,
	TextEditor,
	SystemMonitor,
	MediaPlayer,
};

std::wstring baseName(std::wstring name) {
	std::transform(name.begin(), name.end(), name.begin(), towlower);
	if (name.ends_with(L".exe")) name.resize(name.size() - 4);
	return name;
}

Role roleFor(const std::wstring& name) {
	constexpr std::array terminals {L"foot", L"kitty", L"ghostty", L"alacritty", L"wezterm", L"konsole", L"kgx",
	                                L"gnome-terminal", L"gnome-console", L"ptyxis", L"xfce4-terminal", L"lxterminal",
	                                L"terminator", L"tilix", L"st", L"urxvt", L"uxterm", L"xterm"};
	constexpr std::array files {L"dolphin", L"nautilus", L"nemo", L"thunar", L"pcmanfm", L"pcmanfm-qt", L"caja"};
	constexpr std::array browsers {L"google-chrome-stable", L"google-chrome", L"zen-browser", L"firefox", L"firefox-esr",
	                               L"brave", L"brave-browser", L"chromium", L"chromium-browser", L"microsoft-edge-stable",
	                               L"opera", L"vivaldi", L"vivaldi-stable", L"librewolf", L"floorp", L"waterfox"};
	constexpr std::array editors {L"kate", L"kwrite", L"gnome-text-editor", L"gedit", L"mousepad", L"xed", L"pluma",
	                              L"featherpad", L"leafpad", L"l3afpad"};
	constexpr std::array monitors {L"plasma-systemmonitor", L"gnome-system-monitor", L"ksysguard", L"missioncenter",
	                               L"resources", L"lxtask", L"xfce4-taskmanager"};
	constexpr std::array players {L"mpv", L"vlc", L"celluloid", L"haruna", L"totem", L"smplayer", L"mplayer"};
	const auto in = [&name](const auto& list) { return std::ranges::find(list, name) != list.end(); };
	if (in(players)) return Role::MediaPlayer;
	if (in(terminals)) return Role::Terminal;
	if (in(files)) return Role::Files;
	if (in(browsers)) return Role::Browser;
	if (in(editors)) return Role::TextEditor;
	if (in(monitors)) return Role::SystemMonitor;
	return Role::Unknown;
}

std::wstring ownDirectory() {
	std::wstring path(MAX_PATH, L'\0');
	const auto length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
	path.resize(length);
	PathRemoveFileSpecW(path.data());
	path.resize(wcslen(path.c_str()));
	return path;
}

std::wstring realProgram(const std::wstring& name) {
	const auto own = ownDirectory();
	const auto path = environment(L"PATH");
	size_t start = 0;
	while (start <= path.size()) {
		auto end = path.find(L';', start);
		if (end == path.npos) end = path.size();
		auto directory = path.substr(start, end - start);
		start = end + 1;
		while (!directory.empty() && (directory.back() == L'\\' || directory.back() == L'/')) directory.pop_back();
		if (directory.empty() || _wcsicmp(directory.c_str(), own.c_str()) == 0) continue;
		const auto candidate = directory + L"\\" + name + L".exe";
		if (GetFileAttributesW(candidate.c_str()) != INVALID_FILE_ATTRIBUTES) return candidate;
	}
	return {};
}

std::wstring quoted(const std::wstring& argument) {
	if (!argument.empty() && argument.find_first_of(L" \t\"") == argument.npos) return argument;
	std::wstring result = L"\"";
	for (auto ch: argument) {
		if (ch == L'"') result += L'\\';
		result += ch;
	}
	return result + L'"';
}

bool open(const std::wstring& file, const std::wstring& parameters = {}) {
	SHELLEXECUTEINFOW info {};
	info.cbSize = sizeof(info);
	info.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC;
	info.lpVerb = L"open";
	info.lpFile = file.c_str();
	info.lpParameters = parameters.empty() ? nullptr : parameters.c_str();
	info.nShow = SW_SHOWNORMAL;
	return ShellExecuteExW(&info) != FALSE;
}

std::wstring associatedProgram(const wchar_t* type, ASSOCF flags) {
	std::wstring program(MAX_PATH, L'\0');
	auto size = static_cast<DWORD>(program.size());
	if (FAILED(AssocQueryStringW(flags, ASSOCSTR_EXECUTABLE, type, L"open", program.data(), &size))) return {};
	program.resize(size > 0 ? size - 1 : 0);
	return program;
}

std::vector<std::wstring> operands(int argc, wchar_t** argv) {
	std::vector<std::wstring> result;
	auto options = true;
	for (int i = 1; i < argc; i++) {
		std::wstring argument = argv[i];
		if (options && argument == L"--") {
			options = false;
			continue;
		}
		if (options && argument.starts_with(L'-')) continue;
		result.push_back(std::move(argument));
	}
	return result;
}

std::wstring windowsPath(const std::wstring& target) {
	if (isUri(target) && !target.starts_with(L"file:")) return target;
	auto path = localPath(target);
	return path.empty() ? target : path;
}

std::vector<std::wstring> terminalCommand(const std::wstring& name, int argc, wchar_t** argv) {
	constexpr std::array valued {L"-T", L"--title", L"-o", L"--override", L"--class", L"--app-id", L"-a", L"-c",
	                             L"--config", L"-d", L"--directory", L"-D", L"--working-directory", L"--name"};
	const auto positional = name == L"foot" || name == L"kitty";
	for (int i = 1; i < argc; i++) {
		const std::wstring_view argument = argv[i];
		if (argument == L"-e" || argument == L"-x" || argument == L"--" || argument == L"--command"
		    || argument == L"--execute") {
			return {argv + i + 1, argv + argc};
		}
		if (std::ranges::find(valued, argument) != valued.end()) {
			i++;
			continue;
		}
		if (positional && !argument.starts_with(L'-')) return {argv + i, argv + argc};
	}
	return {};
}

std::wstring riceportShell() {
	auto root = environment(L"RICEPORT_ROOT");
	if (root.empty()) {
		root = environment(L"LOCALAPPDATA");
		if (root.empty()) return {};
		root += L"\\Riceport\\root";
	}
	auto shell = root + L"\\usr\\bin\\bash.exe";
	return GetFileAttributesW(shell.c_str()) == INVALID_FILE_ATTRIBUTES ? std::wstring() : shell;
}

bool terminal(const std::vector<std::wstring>& command) {
	if (command.empty()) return open(L"wt.exe") || open(L"cmd.exe");
	std::wstring line;
	for (const auto& part: command) {
		if (!line.empty()) line += L' ';
		line += part;
	}
	const auto shell = riceportShell();
	if (shell.empty()) return false;
	const auto parameters = quoted(shell) + L" -lc " + quoted(line);
	return open(L"wt.exe", L"-- " + parameters) || open(shell, L"-lc " + quoted(line));
}

bool passThrough(const std::wstring& program, int argc, wchar_t** argv) {
	std::wstring parameters;
	for (int i = 1; i < argc; i++) {
		if (!parameters.empty()) parameters += L' ';
		parameters += quoted(argv[i]);
	}
	return open(program, parameters);
}

std::wstring comparable(const std::wstring& name) {
	std::wstring result;
	for (auto ch: name) {
		if (ch == L' ' || ch == L'-' || ch == L'_' || ch == L'.') continue;
		result += static_cast<wchar_t>(towlower(ch));
	}
	return result;
}

std::wstring startMenuApp(const std::wstring& name) {
	const auto wanted = comparable(name);
	if (wanted.empty()) return {};
	const auto initialized = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
	std::wstring found;
	IShellItem* folder = nullptr;
	if (SUCCEEDED(SHCreateItemFromParsingName(L"shell:AppsFolder", nullptr, IID_PPV_ARGS(&folder)))) {
		IEnumShellItems* items = nullptr;
		if (SUCCEEDED(folder->BindToHandler(nullptr, BHID_EnumItems, IID_PPV_ARGS(&items)))) {
			IShellItem* item = nullptr;
			while (found.empty() && items->Next(1, &item, nullptr) == S_OK) {
				PWSTR display = nullptr;
				if (SUCCEEDED(item->GetDisplayName(SIGDN_NORMALDISPLAY, &display))) {
					if (comparable(display) == wanted) {
						PWSTR parsing = nullptr;
						if (SUCCEEDED(item->GetDisplayName(SIGDN_PARENTRELATIVEPARSING, &parsing))) {
							found = parsing;
							CoTaskMemFree(parsing);
						}
					}
					CoTaskMemFree(display);
				}
				item->Release();
			}
			items->Release();
		}
		folder->Release();
	}
	if (initialized) CoUninitialize();
	return found;
}

bool startApp(const std::wstring& name) {
	const auto app = startMenuApp(name);
	return !app.empty() && open(L"shell:AppsFolder\\" + app);
}

bool files(const std::vector<std::wstring>& targets) {
	if (targets.empty()) return open(L"explorer.exe");
	const auto path = windowsPath(targets.back());
	const auto attributes = GetFileAttributesW(path.c_str());
	if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
		return open(L"explorer.exe", L"/select," + quoted(path));
	}
	return open(L"explorer.exe", quoted(path));
}

bool mediaPlayer(const std::vector<std::wstring>& targets) {
	if (targets.empty()) return false;
	auto opened = true;
	for (const auto& target: targets) opened = open(windowsPath(target)) && opened;
	return opened;
}

bool browser(const std::vector<std::wstring>& targets) {
	if (targets.empty()) {
		const auto program = associatedProgram(L"https", ASSOCF_IS_PROTOCOL);
		return !program.empty() && open(program);
	}
	auto opened = true;
	for (const auto& target: targets) opened = open(windowsPath(target)) && opened;
	return opened;
}

std::wstring chromiumProgram(const std::wstring& name) {
	const wchar_t* relative = nullptr;
	if (name == L"google-chrome-stable" || name == L"google-chrome") relative = L"/Google/Chrome/Application/chrome.exe";
	else if (name == L"brave" || name == L"brave-browser") relative = L"/BraveSoftware/Brave-Browser/Application/brave.exe";
	else if (name == L"chromium" || name == L"chromium-browser") relative = L"/Chromium/Application/chrome.exe";
	if (relative == nullptr) return {};
	for (const auto* base: {L"ProgramFiles", L"ProgramFiles(x86)", L"LOCALAPPDATA"}) {
		const auto dir = environment(base);
		if (dir.empty()) continue;
		auto candidate = dir + relative;
		std::ranges::replace(candidate, L'/', L'\\');
		if (GetFileAttributesW(candidate.c_str()) != INVALID_FILE_ATTRIBUTES) return candidate;
	}
	return {};
}

bool running(const std::wstring& program) {
	auto* snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
	if (snapshot == INVALID_HANDLE_VALUE) return false;
	const auto exe = std::wstring(PathFindFileNameW(program.c_str()));
	PROCESSENTRY32W entry {};
	entry.dwSize = sizeof(entry);
	auto found = false;
	for (auto more = Process32FirstW(snapshot, &entry); more && !found; more = Process32NextW(snapshot, &entry)) {
		if (_wcsicmp(entry.szExeFile, exe.c_str()) != 0) continue;
		auto* process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID);
		if (process == nullptr) continue;
		std::wstring path(MAX_PATH, L'\0');
		auto size = static_cast<DWORD>(path.size());
		if (QueryFullProcessImageNameW(process, 0, path.data(), &size)) {
			path.resize(size);
			found = _wcsicmp(path.c_str(), program.c_str()) == 0;
		}
		CloseHandle(process);
	}
	CloseHandle(snapshot);
	return found;
}

bool textEditor(const std::vector<std::wstring>& targets) {
	auto program = associatedProgram(L".txt", ASSOCF_NONE);
	if (program.empty()) program = L"notepad.exe";
	std::wstring parameters;
	for (const auto& target: targets) {
		if (!parameters.empty()) parameters += L' ';
		parameters += quoted(windowsPath(target));
	}
	return open(program, parameters);
}

}

int wmain(int argc, wchar_t** argv) {
	const auto name = baseName(PathFindFileNameW(argv[0]));
	if (const auto program = realProgram(name); !program.empty()) {
		if (passThrough(program, argc, argv)) return 0;
	}
	const auto role = roleFor(name);
	if (role == Role::Browser && std::ranges::any_of(argv + 1, argv + argc, [](const wchar_t* argument) {
		    return std::wstring_view(argument) == L"--no-startup-window";
	    }))
	{
		const auto program = chromiumProgram(name);
		if (!program.empty() && running(program)) passThrough(program, argc, argv);
		return 0;
	}
	const auto targets = operands(argc, argv);
	auto launched = false;
	switch (role) {
	case Role::Terminal: launched = terminal(terminalCommand(name, argc, argv)); break;
	case Role::Files: launched = files(targets); break;
	case Role::Browser: launched = browser(targets); break;
	case Role::TextEditor: launched = textEditor(targets); break;
	case Role::SystemMonitor: launched = open(L"taskmgr.exe"); break;
	case Role::MediaPlayer: launched = mediaPlayer(targets); break;
	case Role::Unknown:
		if (startApp(name)) return 0;
		std::fputs("riceport: this program has no Windows counterpart\n", stderr);
		return 127;
	}
	if (launched) return 0;
	std::fprintf(stderr, "riceport: Windows could not start the counterpart (error %lu)\n", GetLastError());
	return 4;
}
