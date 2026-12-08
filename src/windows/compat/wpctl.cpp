#include <windows.h>
#include <endpointvolume.h>
#include <mmdeviceapi.h>

#include <algorithm>
#include <cstdio>
#include <cwchar>
#include <optional>
#include <string>
#include <vector>

namespace {

int fail(const wchar_t* message, const std::wstring& detail = {}) {
	std::fwprintf(stderr, L"wpctl: %ls%ls\n", message, detail.c_str());
	return 1;
}

std::optional<EDataFlow> flowFor(const std::wstring& id) {
	if (id == L"@DEFAULT_AUDIO_SINK@" || id == L"@DEFAULT_SINK@") return eRender;
	if (id == L"@DEFAULT_AUDIO_SOURCE@" || id == L"@DEFAULT_SOURCE@") return eCapture;
	return {};
}

IAudioEndpointVolume* endpoint(EDataFlow flow) {
	IMMDeviceEnumerator* enumerator = nullptr;
	if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator))))
		return nullptr;
	IMMDevice* device = nullptr;
	IAudioEndpointVolume* volume = nullptr;
	if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(flow, eConsole, &device))) {
		device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&volume));
		device->Release();
	}
	enumerator->Release();
	return volume;
}

struct VolumeChange {
	float value = 0;
	int direction = 0;
};

std::optional<VolumeChange> parseVolume(std::wstring text) {
	VolumeChange change;
	if (text.ends_with(L"+")) change.direction = 1;
	else if (text.ends_with(L"-")) change.direction = -1;
	if (change.direction != 0) text.pop_back();
	const auto percent = text.ends_with(L"%");
	if (percent) text.pop_back();
	wchar_t* end = nullptr;
	const auto value = std::wcstof(text.c_str(), &end);
	if (text.empty() || end == nullptr || *end != L'\0' || value < 0) return {};
	change.value = percent ? value / 100.0f : value;
	return change;
}

int setVolume(const std::vector<std::wstring>& arguments) {
	if (arguments.size() < 4) return fail(L"usage: set-volume ID VOL[%][+/-] [-l LIMIT]");
	const auto flow = flowFor(arguments[2]);
	if (!flow) return fail(L"only the default sink and source exist on Windows: ", arguments[2]);
	const auto change = parseVolume(arguments[3]);
	if (!change) return fail(L"invalid volume ", arguments[3]);
	auto limit = 1.0f;
	for (size_t i = 4; i + 1 < arguments.size(); ++i) {
		if (arguments[i] == L"-l" || arguments[i] == L"--limit") limit = std::wcstof(arguments[i + 1].c_str(), nullptr);
	}
	limit = std::clamp(limit, 0.0f, 1.0f);
	auto* volume = endpoint(*flow);
	if (!volume) return fail(L"no audio device");
	auto current = 0.0f;
	volume->GetMasterVolumeLevelScalar(&current);
	auto target = change->direction == 0 ? change->value : current + change->direction * change->value;
	if (change->direction >= 0) target = std::min(target, limit);
	target = std::clamp(target, 0.0f, 1.0f);
	const auto ok = SUCCEEDED(volume->SetMasterVolumeLevelScalar(target, nullptr));
	volume->Release();
	return ok ? 0 : fail(L"Windows refused the volume");
}

int setMute(const std::vector<std::wstring>& arguments) {
	if (arguments.size() < 4) return fail(L"usage: set-mute ID 1|0|toggle");
	const auto flow = flowFor(arguments[2]);
	if (!flow) return fail(L"only the default sink and source exist on Windows: ", arguments[2]);
	auto* volume = endpoint(*flow);
	if (!volume) return fail(L"no audio device");
	BOOL muted = FALSE;
	volume->GetMute(&muted);
	const auto& value = arguments[3];
	const BOOL wanted = value == L"toggle" ? !muted : (value == L"1" || value == L"true" ? TRUE : FALSE);
	const auto ok = SUCCEEDED(volume->SetMute(wanted, nullptr));
	volume->Release();
	return ok ? 0 : fail(L"Windows refused the mute");
}

int getVolume(const std::vector<std::wstring>& arguments) {
	if (arguments.size() < 3) return fail(L"usage: get-volume ID");
	const auto flow = flowFor(arguments[2]);
	if (!flow) return fail(L"only the default sink and source exist on Windows: ", arguments[2]);
	auto* volume = endpoint(*flow);
	if (!volume) return fail(L"no audio device");
	auto level = 0.0f;
	BOOL muted = FALSE;
	volume->GetMasterVolumeLevelScalar(&level);
	volume->GetMute(&muted);
	volume->Release();
	std::wprintf(L"Volume: %.2f%ls\n", level, muted ? L" [MUTED]" : L"");
	return 0;
}

}

int wmain(int argc, wchar_t** argv) {
	std::vector<std::wstring> arguments(argv, argv + argc);
	if (argc < 2) return fail(L"missing command");
	CoInitializeEx(nullptr, COINIT_MULTITHREADED);
	const auto& command = arguments[1];
	if (command == L"set-volume") return setVolume(arguments);
	if (command == L"set-mute") return setMute(arguments);
	if (command == L"get-volume") return getVolume(arguments);
	return fail(L"this command is not available on Windows: ", command);
}
