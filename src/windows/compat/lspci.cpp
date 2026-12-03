#include <windows.h>
#include <setupapi.h>

#include <cstdio>
#include <string>
#include <string_view>

namespace {

bool property(HDEVINFO devices, SP_DEVINFO_DATA& device, DWORD key, void* value, DWORD size) {
	return SetupDiGetDeviceRegistryPropertyW(devices, &device, key, nullptr, static_cast<BYTE*>(value), size, nullptr);
}

std::string utf8(const wchar_t* value) {
	const auto length = WideCharToMultiByte(CP_UTF8, 0, value, -1, nullptr, 0, nullptr, nullptr);
	if (length <= 0) return {};
	std::string result(length, '\0');
	WideCharToMultiByte(CP_UTF8, 0, value, -1, result.data(), length, nullptr, nullptr);
	result.pop_back();
	return result;
}

}

int wmain(int argc, wchar_t** argv) {
	if (argc > 1) {
		if (argc == 2 && (std::wstring_view(argv[1]) == L"--help" || std::wstring_view(argv[1]) == L"-h")) {
			std::puts("Usage: lspci (list present PCI devices)");
			return 0;
		}
		std::fputs("lspci: unsupported option\n", stderr);
		return 1;
	}
	const auto devices = SetupDiGetClassDevsW(nullptr, L"PCI", nullptr, DIGCF_PRESENT | DIGCF_ALLCLASSES);
	if (devices == INVALID_HANDLE_VALUE) return 1;
	SP_DEVINFO_DATA device {.cbSize = sizeof(device)};
	for (DWORD index = 0; SetupDiEnumDeviceInfo(devices, index, &device); ++index) {
		DWORD bus = 0;
		DWORD address = 0;
		if (!property(devices, device, SPDRP_BUSNUMBER, &bus, sizeof(bus)) ||
		    !property(devices, device, SPDRP_ADDRESS, &address, sizeof(address))) continue;
		wchar_t description[512] {};
		if (!property(devices, device, SPDRP_FRIENDLYNAME, description, sizeof(description)) &&
		    !property(devices, device, SPDRP_DEVICEDESC, description, sizeof(description))) continue;
		wchar_t category[128] {};
		property(devices, device, SPDRP_CLASS, category, sizeof(category));
		const auto* label = _wcsicmp(category, L"Display") == 0 ? L"VGA compatible controller" : category;
		std::printf("%02lx:%02lx.%lu %s: %s\n", bus, address >> 16, address & 0xffff,
		            utf8(label).c_str(), utf8(description).c_str());
	}
	SetupDiDestroyDeviceInfoList(devices);
	return 0;
}
