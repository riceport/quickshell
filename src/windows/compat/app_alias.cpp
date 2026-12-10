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

// Starts a program without going through the Windows shell, whose ShellExecuteExW takes close to half a second
// in a process that has just started. False when only the shell can open it: documents, links, packaged programs
// and the ones that ask for elevation.
bool startProgram(const std::wstring& file, const std::wstring& parameters) {
	if (_wcsicmp(PathFindExtensionW(file.c_str()), L".exe") != 0) return false;
	const auto program = file.find_first_of(L"\\/") == file.npos ? realProgram(baseName(file)) : file;
	if (program.empty() || StrStrIW(program.c_str(), L"\\Program Files\\WindowsApps\\") != nullptr) return false;
	auto command = L'"' + program + L'"';
	if (!parameters.empty()) command += L' ' + parameters;
	STARTUPINFOW startup {};
	startup.cb = sizeof(startup);
	startup.dwFlags = STARTF_USESHOWWINDOW;
	startup.wShowWindow = SW_SHOWNORMAL;
	PROCESS_INFORMATION process {};
	if (!CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, FALSE,
	                    CREATE_NEW_CONSOLE | CREATE_DEFAULT_ERROR_MODE, nullptr, nullptr, &startup, &process))
		return false;
	CloseHandle(process.hThread);
	CloseHandle(process.hProcess);
	return true;
}

bool open(const std::wstring& file, const std::wstring& parameters = {}) {
	if (startProgram(file, parameters)) return true;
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

std::wstring trim(std::wstring text);
std::string utf8(const std::wstring& text);

// The Windows Terminal profile with the look of the dot's own terminal (written by the terminal theme service),
// when there is one for this terminal.
std::wstring dotProfile(const std::wstring& name) {
	if (name != L"foot" && name != L"kitty") return {};
	const auto local = environment(L"LOCALAPPDATA");
	if (local.empty()) return {};
	auto* file = CreateFileW((local + L"\\Microsoft\\Windows Terminal\\Fragments\\Riceport\\riceport.json").c_str(),
	                         GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
	if (file == INVALID_HANDLE_VALUE) return {};
	std::string text;
	std::array<char, 8192> buffer {};
	DWORD read = 0;
	while (ReadFile(file, buffer.data(), static_cast<DWORD>(buffer.size()), &read, nullptr) && read > 0) text.append(buffer.data(), read);
	CloseHandle(file);
	const auto profile = L"Riceport " + name;
	return text.find("\"" + utf8(profile) + "\"") == text.npos ? std::wstring() : profile;
}

bool terminal(const std::wstring& name, const std::vector<std::wstring>& command) {
	const auto profile = dotProfile(name);
	const auto withProfile = profile.empty() ? std::wstring() : L"-p " + quoted(profile) + L" ";
	if (command.empty()) return open(L"wt.exe", trim(withProfile)) || open(L"cmd.exe");
	std::wstring line;
	for (const auto& part: command) {
		if (!line.empty()) line += L' ';
		line += part;
	}
	const auto shell = riceportShell();
	if (shell.empty()) return false;
	const auto parameters = quoted(shell) + L" -lc " + quoted(line);
	return open(L"wt.exe", withProfile + L"-- " + parameters) || open(shell, L"-lc " + quoted(line));
}

std::wstring trim(std::wstring text) {
	const auto first = text.find_first_not_of(L" \t\r\n");
	if (first == text.npos) return {};
	const auto last = text.find_last_not_of(L" \t\r\n");
	return text.substr(first, last - first + 1);
}

std::wstring utf16(const std::string& text) {
	if (text.empty()) return {};
	const auto size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
	std::wstring result(size, L'\0');
	MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), size);
	return result;
}

std::string utf8(const std::wstring& text) {
	if (text.empty()) return {};
	const auto size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
	std::string result(size, '\0');
	WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), size, nullptr, nullptr);
	return result;
}

std::wstring windowsForm(const std::wstring& path) { return path.empty() || path.starts_with(L'/') ? std::wstring() : path; }

// foot.ini: key=value lines grouped under [section]; keys before any section belong to [main].
std::vector<std::array<std::wstring, 3>> footSettings(const std::wstring& file) {
	std::vector<std::array<std::wstring, 3>> settings;
	auto* handle = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
	if (handle == INVALID_HANDLE_VALUE) return settings;
	std::string raw;
	std::array<char, 4096> buffer {};
	DWORD read = 0;
	while (ReadFile(handle, buffer.data(), static_cast<DWORD>(buffer.size()), &read, nullptr) && read > 0) raw.append(buffer.data(), read);
	CloseHandle(handle);
	std::wstring section = L"main";
	size_t start = 0;
	const auto text = utf16(raw);
	while (start < text.size()) {
		auto end = text.find(L'\n', start);
		if (end == text.npos) end = text.size();
		auto line = trim(text.substr(start, end - start));
		start = end + 1;
		if (line.empty() || line.starts_with(L'#')) continue;
		if (line.starts_with(L'[') && line.ends_with(L']')) {
			section = trim(line.substr(1, line.size() - 2));
			continue;
		}
		const auto equals = line.find(L'=');
		if (equals == line.npos) continue;
		settings.push_back({section, trim(line.substr(0, equals)), trim(line.substr(equals + 1))});
	}
	return settings;
}

// The kitty options that give foot's settings the same look and behaviour. What kitty has no match for is left out.
std::wstring kittyFromFoot(const std::wstring& footIni) {
	std::wstring conf = L"# Made by Riceport from " + footIni + L" to run foot's settings in kitty.\n";
	// foot draws no decorations under Hyprland, has no exit prompt, and Riceport draws the blur itself.
	conf += L"hide_window_decorations yes\nconfirm_os_window_close 0\nbackground_blur 0\n";
	for (const auto& [section, key, value]: footSettings(footIni)) {
		if (section == L"main" && key == L"shell") {
			// kitty starts the shell with Windows' process call: give it the program's full path, with "/".
			const auto space = value.find(L' ');
			auto program = value.substr(0, space);
			if (program.find_first_of(L"/\\") == program.npos) program = realProgram(program);
			else program = windowsPath(program);
			std::ranges::replace(program, L'\\', L'/');
			if (!program.empty()) conf += L"shell " + program + (space == value.npos ? L"" : value.substr(space)) + L"\n";
		}
		else if (section == L"main" && key == L"font") {
			// font=Family:size=12,Fallback:size=12
			auto first = value.substr(0, value.find(L','));
			const auto colon = first.find(L':');
			conf += L"font_family " + trim(first.substr(0, colon)) + L"\n";
			if (colon != first.npos) {
				const auto size = first.find(L"size=", colon);
				if (size != first.npos) conf += L"font_size " + trim(first.substr(size + 5, first.find(L':', size) - size - 5)) + L"\n";
			}
		} else if (section == L"main" && key == L"pad") {
			// pad=HORIZONTALxVERTICAL; kitty's two values are vertical then horizontal.
			const auto cross = value.find(L'x');
			if (cross != value.npos) {
				auto vertical = value.substr(cross + 1);
				vertical = vertical.substr(0, vertical.find(L' '));
				conf += L"window_padding_width " + vertical + L" " + value.substr(0, cross) + L"\n";
			}
		} else if (section == L"main" && key == L"letter-spacing") conf += L"modify_font cell_width " + value + L"px\n";
		else if (section == L"scrollback" && key == L"lines") conf += L"scrollback_lines " + value + L"\n";
		else if (section == L"cursor" && key == L"style") conf += L"cursor_shape " + value + L"\n";
		else if (section == L"cursor" && key == L"beam-thickness") conf += L"cursor_beam_thickness " + value + L"\n";
		else if (section == L"cursor" && key == L"blink") conf += std::wstring(L"cursor_blink_interval ") + (value == L"yes" ? L"-1" : L"0") + L"\n";
		else if ((section == L"colors" || section == L"colors-dark") && key == L"alpha") conf += L"background_opacity " + value + L"\n";
		else if ((section == L"colors" || section == L"colors-dark") && key.size() <= 8
		         && (key == L"foreground" || key == L"background" || key.starts_with(L"regular") || key.starts_with(L"bright"))) {
			// Colours without the leading '#'; regularN and brightN are the 16 terminal colours.
			auto name = key;
			if (key.starts_with(L"regular")) name = L"color" + key.substr(7);
			else if (key.starts_with(L"bright")) name = L"color" + std::to_wstring(8 + _wtoi(key.substr(6).c_str()));
			conf += name + L" #" + value + L"\n";
		}
	}
	return conf;
}

// foot is Wayland only. With kitty installed it opens in kitty with the dot's foot.ini translated, so the
// dot's terminal looks as it does on Linux.
bool footInKitty(const std::wstring& kitty, int argc, wchar_t** argv) {
	std::wstring footIni;
	std::wstring kittyArguments;
	std::vector<std::wstring> command;
	for (int i = 1; i < argc; i++) {
		const std::wstring argument = argv[i];
		const auto next = [&]() { return i + 1 < argc ? std::wstring(argv[++i]) : std::wstring(); };
		if (argument == L"-c" || argument == L"--config") footIni = windowsPath(next());
		else if (argument.starts_with(L"--config=")) footIni = windowsPath(argument.substr(9));
		else if (argument == L"-T" || argument == L"--title") kittyArguments += L" --title " + quoted(next());
		else if (argument.starts_with(L"--title=")) kittyArguments += L" --title " + quoted(argument.substr(8));
		else if (argument == L"-a" || argument == L"--app-id") kittyArguments += L" --class " + quoted(next());
		else if (argument.starts_with(L"--app-id=")) kittyArguments += L" --class " + quoted(argument.substr(9));
		else if (argument == L"-D" || argument == L"--working-directory") kittyArguments += L" --directory " + quoted(windowsPath(next()));
		else if (argument.starts_with(L"--working-directory=")) kittyArguments += L" --directory " + quoted(windowsPath(argument.substr(20)));
		else if (argument == L"-o" || argument == L"--override" || argument == L"-w" || argument == L"--window-size-pixels"
		         || argument == L"-W" || argument == L"--window-size-chars" || argument == L"-L" || argument == L"--log-level"
		         || argument == L"-l" || argument == L"--log-colorize" || argument == L"-s" || argument == L"--server")
			next();
		else if (argument == L"-e" || argument == L"--") {
			command.assign(argv + i + 1, argv + argc);
			break;
		} else if (!argument.starts_with(L'-')) {
			command.assign(argv + i, argv + argc);
			break;
		}
	}
	if (footIni.empty()) {
		if (const auto config = windowsForm(environment(L"XDG_CONFIG_HOME")); !config.empty()) footIni = config + L"\\foot\\foot.ini";
		if (footIni.empty() || GetFileAttributesW(footIni.c_str()) == INVALID_FILE_ATTRIBUTES) {
			const auto home = windowsForm(environment(L"HOME"));
			footIni = home.empty() ? std::wstring() : home + L"\\.config\\foot\\foot.ini";
		}
	}
	std::wstring conf;
	if (!footIni.empty() && GetFileAttributesW(footIni.c_str()) != INVALID_FILE_ATTRIBUTES) {
		auto cache = windowsForm(environment(L"XDG_CACHE_HOME"));
		if (cache.empty()) cache = environment(L"TEMP");
		CreateDirectoryW((cache + L"\\riceport").c_str(), nullptr);
		conf = cache + L"\\riceport\\foot-in-kitty.conf";
		const auto text = utf8(kittyFromFoot(footIni));
		auto* handle = CreateFileW(conf.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
		DWORD written = 0;
		const auto ok = handle != INVALID_HANDLE_VALUE
		                && WriteFile(handle, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
		if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle);
		if (!ok) conf.clear();
	}
	std::wstring parameters = conf.empty() ? std::wstring() : L"--config " + quoted(conf);
	parameters += kittyArguments;
	for (const auto& part: command) parameters += L" " + quoted(part);
	return open(kitty, trim(parameters));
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
	if (name == L"foot") {
		if (const auto kitty = realProgram(L"kitty"); !kitty.empty() && footInKitty(kitty, argc, argv)) return 0;
	}
	const auto targets = operands(argc, argv);
	auto launched = false;
	switch (role) {
	case Role::Terminal: launched = terminal(name, terminalCommand(name, argc, argv)); break;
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
