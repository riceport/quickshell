// Runs a Windows build of a Linux tool so it finds its files where Linux would.
//
// The layer's tools (starship, fastfetch) are Windows builds: they ask Windows
// for the home folder, which is the Windows profile, while the dots keep their
// configuration in the layer's home ($HOME, $XDG_CONFIG_HOME). Installed under
// the tool's name ahead of the real program on PATH, this bridge points the tool
// at the dot's configuration and, for starship, shows the layer's home as "~".

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>

#include <algorithm>
#include <array>
#include <cwctype>
#include <string>
#include <string_view>
#include <vector>

namespace {

std::wstring environment(const wchar_t* name) {
	const auto size = GetEnvironmentVariableW(name, nullptr, 0);
	if (size == 0) return {};
	std::wstring value(size, L'\0');
	value.resize(GetEnvironmentVariableW(name, value.data(), size));
	return value;
}

std::wstring forwardSlashes(std::wstring path) {
	std::ranges::replace(path, L'\\', L'/');
	while (path.size() > 3 && path.back() == L'/') path.pop_back();
	return path;
}

std::wstring lower(std::wstring text) {
	std::ranges::transform(text, text.begin(), [](wchar_t ch) { return static_cast<wchar_t>(towlower(ch)); });
	return text;
}

bool exists(const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }

std::wstring ownPath() {
	std::wstring path(MAX_PATH, L'\0');
	path.resize(GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size())));
	return path;
}

std::wstring toolName() {
	auto name = lower(PathFindFileNameW(ownPath().c_str()));
	if (name.ends_with(L".exe")) name.resize(name.size() - 4);
	return name;
}

// The same program further along PATH, skipping this bridge's own folder.
std::wstring realProgram(const std::wstring& name) {
	auto own = ownPath();
	PathRemoveFileSpecW(own.data());
	own = lower(forwardSlashes(own.c_str()));
	const auto path = environment(L"PATH");
	size_t start = 0;
	while (start <= path.size()) {
		auto end = path.find(L';', start);
		if (end == path.npos) end = path.size();
		const auto directory = forwardSlashes(path.substr(start, end - start));
		start = end + 1;
		if (directory.empty() || lower(directory) == own) continue;
		const auto candidate = directory + L"/" + name + L".exe";
		if (exists(candidate)) {
			auto native = candidate;
			std::ranges::replace(native, L'/', L'\\');
			return native;
		}
	}
	return {};
}

// The arguments as the caller wrote them, after the program name, so quoting survives untouched.
std::wstring argumentTail() {
	const std::wstring_view line = GetCommandLineW();
	size_t i = 0;
	if (!line.empty() && line[0] == L'"') {
		i = line.find(L'"', 1);
		i = i == line.npos ? line.size() : i + 1;
	} else {
		while (i < line.size() && line[i] != L' ' && line[i] != L'\t') i++;
	}
	while (i < line.size() && (line[i] == L' ' || line[i] == L'\t')) i++;
	return std::wstring(line.substr(i));
}

std::wstring quoted(const std::wstring& argument) {
	std::wstring result = L"\"";
	for (auto ch: argument) {
		if (ch == L'"') result += L'\\';
		result += ch;
	}
	return result + L'"';
}

// Starts the real program and waits. With `capture` its standard output is returned instead of shown.
DWORD run(const std::wstring& program, const std::wstring& arguments, std::string* capture) {
	auto line = quoted(program) + (arguments.empty() ? L"" : L" " + arguments);
	STARTUPINFOW startup {};
	startup.cb = sizeof(startup);
	HANDLE readEnd = nullptr;
	HANDLE writeEnd = nullptr;
	if (capture != nullptr) {
		SECURITY_ATTRIBUTES security {sizeof(security), nullptr, TRUE};
		if (!CreatePipe(&readEnd, &writeEnd, &security, 0)) return 126;
		SetHandleInformation(readEnd, HANDLE_FLAG_INHERIT, 0);
		startup.dwFlags = STARTF_USESTDHANDLES;
		startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
		startup.hStdOutput = writeEnd;
		startup.hStdError = GetStdHandle(STD_ERROR_HANDLE);
	}
	PROCESS_INFORMATION process {};
	const auto started = CreateProcessW(program.c_str(), line.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr,
	                                    &startup, &process);
	if (writeEnd != nullptr) CloseHandle(writeEnd);
	if (!started) {
		if (readEnd != nullptr) CloseHandle(readEnd);
		return 127;
	}
	if (capture != nullptr) {
		std::array<char, 4096> buffer {};
		DWORD read = 0;
		while (ReadFile(readEnd, buffer.data(), static_cast<DWORD>(buffer.size()), &read, nullptr) && read > 0)
			capture->append(buffer.data(), read);
		CloseHandle(readEnd);
	}
	WaitForSingleObject(process.hProcess, INFINITE);
	DWORD code = 0;
	GetExitCodeProcess(process.hProcess, &code);
	CloseHandle(process.hThread);
	CloseHandle(process.hProcess);
	return code;
}

void write(const std::string& text) {
	DWORD written = 0;
	WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
}

std::string utf8(const std::wstring& text) {
	if (text.empty()) return {};
	const auto size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
	std::string result(size, '\0');
	WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), size, nullptr, nullptr);
	return result;
}

void replaceAll(std::string& text, const std::string& from, const std::string& to) {
	if (from.empty()) return;
	for (auto at = text.find(from); at != text.npos; at = text.find(from, at + to.size())) text.replace(at, from.size(), to);
}

bool hasArgument(const std::vector<std::wstring>& arguments, std::initializer_list<std::wstring_view> names) {
	return std::ranges::any_of(arguments, [&names](const std::wstring& argument) {
		return std::ranges::any_of(names, [&argument](std::wstring_view name) {
			return argument == name || (argument.starts_with(name) && argument.size() > name.size()
			                            && argument[name.size()] == L'=');
		});
	});
}

std::vector<std::wstring> argumentList() {
	int count = 0;
	auto** values = CommandLineToArgvW(GetCommandLineW(), &count);
	std::vector<std::wstring> result;
	for (int i = 1; i < count; i++) result.emplace_back(values[i]);
	LocalFree(values);
	return result;
}

std::wstring windowsProfile() {
	PWSTR path = nullptr;
	std::wstring result;
	if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Profile, 0, nullptr, &path))) result = path;
	CoTaskMemFree(path);
	return forwardSlashes(result);
}

std::wstring layerHome() {
	const auto home = environment(L"HOME");
	return home.empty() || home.starts_with(L'/') ? std::wstring() : forwardSlashes(home);
}

std::wstring currentDirectory() {
	std::wstring path(GetCurrentDirectoryW(0, nullptr), L'\0');
	path.resize(GetCurrentDirectoryW(static_cast<DWORD>(path.size()), path.data()));
	return forwardSlashes(path);
}

int starship() {
	const auto real = realProgram(L"starship");
	if (real.empty()) return 127;
	const auto home = layerHome();
	// Linux starship reads ~/.config/starship.toml.
	if (environment(L"STARSHIP_CONFIG").empty() && !home.empty() && exists(home + L"/.config/starship.toml")) {
		auto config = home + L"/.config/starship.toml";
		SetEnvironmentVariableW(L"STARSHIP_CONFIG", config.c_str());
	}
	const auto arguments = argumentList();
	auto tail = argumentTail();
	const auto command = arguments.empty() ? std::wstring() : arguments.front();

	if (command == L"init") {
		// The init script names the real program by its full path: send the prompts through the bridge too.
		std::string script;
		const auto code = run(real, tail, &script);
		replaceAll(script, utf8(real), utf8(ownPath()));
		write(script);
		return static_cast<int>(code);
	}
	if (command != L"prompt" && command != L"module") return static_cast<int>(run(real, tail, nullptr));

	// The layer's home stands for the Windows profile, which is the home this starship knows: it shows as "~".
	const auto profile = windowsProfile();
	const auto underProfile = [&home, &profile](std::wstring path) {
		path = forwardSlashes(path);
		if (home.empty() || profile.empty()) return path;
		const auto lowerPath = lower(path);
		const auto lowerHome = lower(home);
		if (lowerPath == lowerHome || lowerPath.starts_with(lowerHome + L"/")) return profile + path.substr(home.size());
		return path;
	};
	const auto physical = currentDirectory();
	auto logical = forwardSlashes(environment(L"PWD"));
	if (logical.empty() || logical.starts_with(L'/')) logical = physical;

	// PowerShell's init passes both paths itself; fish's leaves them to starship.
	tail.clear();
	auto hasPath = false;
	auto hasLogical = false;
	for (size_t i = 0; i < arguments.size(); i++) {
		auto argument = arguments[i];
		if (argument.starts_with(L"--logical-path=")) {
			argument = L"--logical-path=" + underProfile(argument.substr(15));
			hasLogical = true;
		} else if ((argument == L"--logical-path" || argument == L"-P") && i + 1 < arguments.size()) {
			tail += L" " + argument + L" " + quoted(underProfile(arguments[++i]));
			hasLogical = true;
			continue;
		} else if (argument.starts_with(L"--path=") || argument == L"--path" || argument == L"-p") {
			hasPath = true;
		}
		tail += L" " + quoted(argument);
	}
	if (!hasPath) tail += L" --path=" + quoted(physical);
	if (!hasLogical) tail += L" --logical-path=" + quoted(underProfile(logical));

	std::string prompt;
	const auto code = run(real, tail, &prompt);
	// The dot asks for the system's path separator, which is "/" in this Linux layer. Bash prompts escape with
	// backslashes, so only shells without that convention get the change.
	const auto shell = lower(environment(L"STARSHIP_SHELL"));
	if (shell == L"fish" || shell == L"zsh" || shell == L"powershell" || shell == L"pwsh") std::ranges::replace(prompt, '\\', '/');
	write(prompt);
	return static_cast<int>(code);
}

std::string readFile(const std::wstring& path) {
	std::string text;
	auto* file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
	if (file == INVALID_HANDLE_VALUE) return text;
	std::array<char, 8192> buffer {};
	DWORD read = 0;
	while (ReadFile(file, buffer.data(), static_cast<DWORD>(buffer.size()), &read, nullptr) && read > 0) text.append(buffer.data(), read);
	CloseHandle(file);
	return text;
}

bool writeFile(const std::wstring& path, const std::string& text) {
	auto* file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
	if (file == INVALID_HANDLE_VALUE) return false;
	DWORD written = 0;
	const auto ok = WriteFile(file, text.data(), static_cast<DWORD>(text.size()), &written, nullptr) && written == text.size();
	CloseHandle(file);
	return ok;
}

std::string jsonString(const std::wstring& text) {
	std::string result = "\"";
	for (auto ch: utf8(text)) {
		if (ch == '"' || ch == '\\') result += '\\';
		result += ch;
	}
	return result + '"';
}

// Linux fastfetch runs a command module through /bin/sh; this Windows build uses cmd.exe. Every command module
// gets the layer's sh right after its type, so one that names its own shell later in the module keeps it.
std::string withLayerShell(std::string config, const std::wstring& shell) {
	const auto addition = ", \"shell\": " + jsonString(shell) + ", \"param\": \"-c\"";
	size_t at = 0;
	while ((at = config.find("\"type\"", at)) != config.npos) {
		auto value = config.find_first_not_of(" \t\r\n", at + 6);
		if (value == config.npos || config[value] != ':') {
			at += 6;
			continue;
		}
		value = config.find_first_not_of(" \t\r\n", value + 1);
		if (value != config.npos && config.compare(value, 9, "\"command\"") == 0) {
			config.insert(value + 9, addition);
			at = value + 9 + addition.size();
		} else {
			at += 6;
		}
	}
	return config;
}

int fastfetch() {
	const auto real = realProgram(L"fastfetch");
	if (real.empty()) return 127;
	const auto arguments = argumentList();
	auto tail = argumentTail();
	// Linux fastfetch loads $XDG_CONFIG_HOME/fastfetch/config.jsonc, then ~/.config/fastfetch/config.jsonc.
	if (!hasArgument(arguments, {L"-c", L"--config", L"--gen-config", L"--gen-config-force", L"--gen-config-full"})) {
		std::vector<std::wstring> places;
		const auto config = environment(L"XDG_CONFIG_HOME");
		if (!config.empty() && !config.starts_with(L'/')) places.push_back(forwardSlashes(config) + L"/fastfetch/config.jsonc");
		if (const auto home = layerHome(); !home.empty()) places.push_back(home + L"/.config/fastfetch/config.jsonc");
		for (const auto& place: places) {
			if (!exists(place)) continue;
			auto chosen = place;
			const auto root = forwardSlashes(environment(L"RICEPORT_ROOT"));
			const auto shell = root + L"/usr/bin/sh.exe";
			const auto cache = forwardSlashes(environment(L"XDG_CACHE_HOME"));
			if (!root.empty() && !root.starts_with(L'/') && exists(shell) && !cache.empty() && !cache.starts_with(L'/')) {
				CreateDirectoryW((cache + L"/riceport").c_str(), nullptr);
				const auto copy = cache + L"/riceport/fastfetch-config.jsonc";
				if (writeFile(copy, withLayerShell(readFile(place), shell))) chosen = copy;
			}
			tail = L"--config " + quoted(chosen) + (tail.empty() ? L"" : L" " + tail);
			break;
		}
	}
	return static_cast<int>(run(real, tail, nullptr));
}

} // namespace

int wmain() {
	const auto name = toolName();
	if (name == L"starship") return starship();
	if (name == L"fastfetch") return fastfetch();
	return 127;
}
