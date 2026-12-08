#include <windows.h>
#include <endpointvolume.h>
#include <mmdeviceapi.h>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace {

constexpr auto SINK = L"default_output";
constexpr auto SOURCE = L"default_input";

struct Module {
	int id = 0;
	std::wstring type;
	std::wstring sink;
	std::wstring source;
};

std::wstring stateFile() {
	wchar_t directory[MAX_PATH] {};
	GetTempPathW(MAX_PATH, directory);
	return std::wstring(directory) + L"riceport-pactl-modules.txt";
}

std::vector<Module> readModules() {
	std::vector<Module> modules;
	std::wifstream file(stateFile());
	std::wstring line;
	while (std::getline(file, line)) {
		std::wistringstream fields(line);
		Module module;
		if (fields >> module.id >> module.type >> module.sink >> module.source) {
			if (module.sink == L"-") module.sink.clear();
			if (module.source == L"-") module.source.clear();
			modules.push_back(module);
		}
	}
	return modules;
}

void writeModules(const std::vector<Module>& modules) {
	std::wofstream file(stateFile(), std::ios::trunc);
	for (const auto& module: modules) {
		file << module.id << L' ' << module.type << L' ' << (module.sink.empty() ? L"-" : module.sink) << L' '
		     << (module.source.empty() ? L"-" : module.source) << L'\n';
	}
}

std::wstring valueOf(const std::vector<std::wstring>& arguments, const std::wstring& key) {
	for (const auto& argument: arguments)
		if (argument.starts_with(key + L"=")) return argument.substr(key.size() + 1);
	return {};
}

bool hasMicrophone() {
	IMMDeviceEnumerator* enumerator = nullptr;
	if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator))))
		return false;
	IMMDevice* device = nullptr;
	const auto found = SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eCapture, eConsole, &device));
	if (device) device->Release();
	enumerator->Release();
	return found;
}

IAudioEndpointVolume* microphoneVolume() {
	IMMDeviceEnumerator* enumerator = nullptr;
	if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator))))
		return nullptr;
	IMMDevice* device = nullptr;
	IAudioEndpointVolume* volume = nullptr;
	if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eCapture, eConsole, &device))) {
		device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&volume));
		device->Release();
	}
	enumerator->Release();
	return volume;
}

int fail(const wchar_t* message) {
	std::fwprintf(stderr, L"pactl: %ls\n", message);
	return 1;
}

int listShort(const std::wstring& what) {
	if (what == L"sinks") {
		std::wprintf(L"0\t%ls\triceport\ts16le 2ch 48000Hz\tRUNNING\n", SINK);
		return 0;
	}
	if (what == L"sources") {
		std::wprintf(L"0\t%ls.monitor\triceport\ts16le 2ch 48000Hz\tRUNNING\n", SINK);
		if (hasMicrophone()) std::wprintf(L"1\t%ls\triceport\ts16le 2ch 48000Hz\tRUNNING\n", SOURCE);
		return 0;
	}
	if (what == L"modules") {
		for (const auto& module: readModules()) std::wprintf(L"%d\t%ls\t\n", module.id, module.type.c_str());
		return 0;
	}
	return fail(L"only sinks, sources and modules can be listed");
}

int loadModule(const std::vector<std::wstring>& arguments) {
	if (arguments.size() < 3) return fail(L"missing module name");
	auto modules = readModules();
	Module module;
	module.id = 536870912;
	for (const auto& existing: modules) module.id = std::max(module.id, existing.id + 1);
	module.type = arguments[2];
	if (module.type == L"module-null-sink") module.sink = valueOf(arguments, L"sink_name");
	else if (module.type == L"module-loopback") {
		module.sink = valueOf(arguments, L"sink");
		module.source = valueOf(arguments, L"source");
	} else {
		return fail(L"only module-null-sink and module-loopback are available");
	}
	modules.push_back(module);
	writeModules(modules);
	std::wprintf(L"%d\n", module.id);
	return 0;
}

int unloadModule(const std::vector<std::wstring>& arguments) {
	if (arguments.size() < 3) return fail(L"missing module");
	auto modules = readModules();
	std::erase_if(modules, [&](const Module& module) {
		return std::to_wstring(module.id) == arguments[2] || module.type == arguments[2];
	});
	writeModules(modules);
	return 0;
}

int sourceMute(const std::vector<std::wstring>& arguments, bool set) {
	auto* volume = microphoneVolume();
	if (!volume) return fail(L"no microphone");
	BOOL muted = FALSE;
	volume->GetMute(&muted);
	auto result = 0;
	if (set) {
		if (arguments.size() < 4) result = fail(L"missing mute value");
		else {
			const auto& value = arguments[3];
			const auto wanted = value == L"toggle" ? !muted : (value == L"1" || value == L"true" || value == L"yes");
			if (FAILED(volume->SetMute(wanted, nullptr))) result = fail(L"cannot change the microphone");
		}
	} else {
		std::wprintf(L"Mute: %ls\n", muted ? L"yes" : L"no");
	}
	volume->Release();
	return result;
}

}

int wmain(int argc, wchar_t** argv) {
	std::vector<std::wstring> arguments(argv, argv + argc);
	if (argc < 2) return fail(L"missing command");
	CoInitializeEx(nullptr, COINIT_MULTITHREADED);
	const auto& command = arguments[1];
	if (command == L"get-default-sink") {
		std::wprintf(L"%ls\n", SINK);
		return 0;
	}
	if (command == L"get-default-source") {
		if (!hasMicrophone()) return fail(L"no microphone");
		std::wprintf(L"%ls\n", SOURCE);
		return 0;
	}
	if (command == L"info") {
		std::wprintf(L"Server String: riceport\nServer Name: PulseAudio (on Riceport)\nDefault Sink: %ls\nDefault Source: %ls\n",
		             SINK, hasMicrophone() ? SOURCE : L"");
		return 0;
	}
	if (command == L"list" && argc >= 4 && arguments[2] == L"short") return listShort(arguments[3]);
	if (command == L"load-module") return loadModule(arguments);
	if (command == L"unload-module") return unloadModule(arguments);
	if (command == L"set-source-mute") return sourceMute(arguments, true);
	if (command == L"get-source-mute") return sourceMute(arguments, false);
	return fail(L"this command is not available on Windows");
}
