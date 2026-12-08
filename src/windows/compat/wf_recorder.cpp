#include <windows.h>

#include <cstdio>
#include <cwchar>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace {

struct Options {
	std::wstring file;
	std::wstring output;
	std::wstring geometry;
	std::wstring framerate;
	std::wstring audioSource;
	bool audio = false;
	bool overwrite = false;
};

struct AudioChoice {
	bool output = false;
	bool input = false;
};

void addSource(const std::wstring& source, AudioChoice& choice, int depth) {
	if (source.empty() || source == L"default_output.monitor" || source == L"default_output") {
		choice.output = true;
		return;
	}
	if (source == L"default_input") {
		choice.input = true;
		return;
	}
	if (depth > 2 || !source.ends_with(L".monitor")) return;
	const auto sink = source.substr(0, source.size() - 8);
	wchar_t directory[MAX_PATH] {};
	GetTempPathW(MAX_PATH, directory);
	std::wifstream file(std::wstring(directory) + L"riceport-pactl-modules.txt");
	std::wstring line;
	while (std::getline(file, line)) {
		std::wistringstream fields(line);
		std::wstring id, type, moduleSink, moduleSource;
		if (fields >> id >> type >> moduleSink >> moduleSource && type == L"module-loopback" && moduleSink == sink)
			addSource(moduleSource, choice, depth + 1);
	}
}

std::wstring audioFlag(const Options& options) {
	AudioChoice choice;
	addSource(options.audioSource, choice, 0);
	if (choice.output && choice.input) return L"default_output|default_input";
	if (choice.input) return L"default_input";
	return L"default_output";
}

int fail(const wchar_t* message, const std::wstring& detail = {}) {
	std::fwprintf(stderr, L"wf-recorder: %ls%ls\n", message, detail.c_str());
	return 1;
}

std::wstring ownDirectory() {
	std::wstring path(MAX_PATH, L'\0');
	for (;;) {
		const auto length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
		if (length < path.size()) {
			path.resize(length);
			break;
		}
		path.resize(path.size() * 2);
	}
	return path.substr(0, path.find_last_of(L"\\/"));
}

std::wstring absolutePath(const std::wstring& path) {
	const auto size = GetFullPathNameW(path.c_str(), 0, nullptr, nullptr);
	if (size == 0) return path;
	std::wstring result(size, L'\0');
	result.resize(GetFullPathNameW(path.c_str(), size, result.data(), nullptr));
	return result;
}

std::wstring quoted(const std::wstring& argument) {
	if (!argument.empty() && argument.find_first_of(L" \t\"") == std::wstring::npos) return argument;
	std::wstring result = L"\"";
	size_t slashes = 0;
	for (auto ch: argument) {
		if (ch == L'\\') {
			++slashes;
			continue;
		}
		result.append(ch == L'"' ? slashes * 2 + 1 : slashes, L'\\');
		slashes = 0;
		result += ch;
	}
	result.append(slashes * 2, L'\\');
	return result + L'"';
}

std::optional<std::wstring> regionFromGeometry(const std::wstring& geometry) {
	int x = 0, y = 0, width = 0, height = 0;
	wchar_t trailing = 0;
	if (std::swscanf(geometry.c_str(), L"%d,%d %dx%d%lc", &x, &y, &width, &height, &trailing) != 4) return {};
	if (width <= 0 || height <= 0) return {};
	return std::to_wstring(width) + L'x' + std::to_wstring(height) + L'+' + std::to_wstring(x) + L'+'
	     + std::to_wstring(y);
}

bool takesValue(const std::wstring& name) {
	static const wchar_t* valued[] = {L"-f", L"--file", L"-o", L"--output", L"-g", L"--geometry", L"-r", L"--framerate",
	                                  L"-c", L"--codec", L"-p", L"--codec-param", L"-x", L"--pixel-format", L"-d",
	                                  L"--device", L"-C", L"--audio-codec", L"-P", L"--audio-codec-param", L"-R",
	                                  L"--sample-rate", L"-X", L"--sample-format", L"-F", L"--filter", L"-b",
	                                  L"--bframes", L"-B", L"--buffrate", L"-m", L"--muxer"};
	for (const auto* option: valued)
		if (name == option) return true;
	return false;
}

std::optional<Options> parse(int argc, wchar_t** argv) {
	Options options;
	for (int i = 1; i < argc; ++i) {
		std::wstring argument = argv[i];
		std::wstring value;
		const auto equals = argument.find(L'=');
		if (argument.starts_with(L"--") && equals != std::wstring::npos) {
			value = argument.substr(equals + 1);
			argument.resize(equals);
		} else if (argument == L"--audio" || argument == L"-a" || argument.starts_with(L"-a")) {
			options.audio = true;
			if (argument.starts_with(L"-a") && argument.size() > 2) options.audioSource = argument.substr(2);
			continue;
		} else if (takesValue(argument)) {
			if (i + 1 >= argc) {
				fail(L"missing value for ", argument);
				return {};
			}
			value = argv[++i];
		}
		if (argument == L"-f" || argument == L"--file") options.file = value;
		else if (argument == L"-o" || argument == L"--output") options.output = value;
		else if (argument == L"-g" || argument == L"--geometry") options.geometry = value;
		else if (argument == L"-r" || argument == L"--framerate") options.framerate = value;
		else if (argument == L"--audio" || argument == L"-a") {
			options.audio = true;
			options.audioSource = value;
		} else if (argument == L"-y" || argument == L"--overwrite") options.overwrite = true;
	}
	return options;
}

std::wstring recorderPath() { return ownDirectory() + L"\\gpu-screen-recorder.exe"; }

bool startOutsideTree(std::wstring& command, PROCESS_INFORMATION& process) {
	DWORD shellPid = 0;
	if (auto* shell = GetShellWindow()) GetWindowThreadProcessId(shell, &shellPid);
	if (shellPid == 0) return false;
	auto* parent = OpenProcess(PROCESS_CREATE_PROCESS, FALSE, shellPid);
	if (parent == nullptr) return false;
	SIZE_T size = 0;
	InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
	std::vector<BYTE> buffer(size);
	auto* attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(buffer.data());
	auto started = false;
	if (InitializeProcThreadAttributeList(attributes, 1, 0, &size)) {
		if (UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_PARENT_PROCESS, &parent, sizeof(parent),
		                              nullptr, nullptr))
		{
			STARTUPINFOEXW startup {};
			startup.StartupInfo.cb = sizeof(startup);
			startup.lpAttributeList = attributes;
			started = CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE,
			                         CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr,
			                         &startup.StartupInfo, &process)
			       != FALSE;
		}
		DeleteProcThreadAttributeList(attributes);
	}
	CloseHandle(parent);
	return started;
}

BOOL WINAPI onConsoleEvent(DWORD) {
	auto command = quoted(recorderPath()) + L" --stop";
	STARTUPINFOW startup {sizeof(startup)};
	PROCESS_INFORMATION process {};
	if (CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup,
	                   &process))
	{
		WaitForSingleObject(process.hProcess, 5000);
		CloseHandle(process.hThread);
		CloseHandle(process.hProcess);
	}
	return TRUE;
}

}

int wmain(int argc, wchar_t** argv) {
	const auto options = parse(argc, argv);
	if (!options) return 1;
	const auto file = absolutePath(options->file.empty() ? L"recording.mp4" : options->file);
	if (options->overwrite) DeleteFileW(file.c_str());

	auto command = quoted(recorderPath());
	if (!options->geometry.empty()) {
		const auto region = regionFromGeometry(options->geometry);
		if (!region) return fail(L"invalid geometry ", options->geometry);
		command += L" -w region -region " + *region;
	} else if (!options->output.empty()) {
		command += L" -w " + quoted(options->output);
	} else {
		return fail(L"expected --geometry or --output");
	}
	if (!options->framerate.empty()) command += L" -f " + quoted(options->framerate);
	if (options->audio) command += L" -a " + quoted(audioFlag(*options));
	command += L" -o " + quoted(file) + L" -stop-with " + std::to_wstring(GetCurrentProcessId());

	PROCESS_INFORMATION process {};
	if (!startOutsideTree(command, process)) {
		STARTUPINFOW startup {sizeof(startup)};
		if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
		                    &startup, &process))
			return fail(L"cannot start ", recorderPath());
	}
	CloseHandle(process.hThread);
	SetConsoleCtrlHandler(onConsoleEvent, TRUE);
	WaitForSingleObject(process.hProcess, INFINITE);
	DWORD exitCode = 1;
	GetExitCodeProcess(process.hProcess, &exitCode);
	CloseHandle(process.hProcess);
	return static_cast<int>(exitCode);
}
