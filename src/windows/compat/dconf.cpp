#include <windows.h>

#include <cstdio>
#include <string>
#include <string_view>

namespace {

constexpr auto STORE = L"Software\\Riceport\\dconf";
constexpr auto PERSONALIZE = L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
constexpr std::wstring_view COLOR_SCHEME = L"/org/gnome/desktop/interface/color-scheme";

std::wstring unquoted(std::wstring_view value) {
	if (value.size() >= 2 && (value.front() == L'\'' || value.front() == L'"') && value.back() == value.front()) {
		value.remove_prefix(1);
		value.remove_suffix(1);
	}
	return std::wstring(value);
}

bool setDword(const wchar_t* path, const wchar_t* name, DWORD value) {
	return RegSetKeyValueW(HKEY_CURRENT_USER, path, name, REG_DWORD, &value, sizeof(value)) == ERROR_SUCCESS;
}

bool readDword(const wchar_t* path, const wchar_t* name, DWORD& value) {
	DWORD size = sizeof(value);
	return RegGetValueW(HKEY_CURRENT_USER, path, name, RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS;
}

bool applyColorScheme(const std::wstring& value) {
	const DWORD light = unquoted(value) == L"prefer-dark" ? 0 : 1;
	const auto apps = setDword(PERSONALIZE, L"AppsUseLightTheme", light);
	const auto system = setDword(PERSONALIZE, L"SystemUsesLightTheme", light);
	DWORD_PTR result = 0;
	SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, reinterpret_cast<LPARAM>(L"ImmersiveColorSet"),
	                    SMTO_ABORTIFHUNG, 200, &result);
	return apps && system;
}

bool write(std::wstring_view key, const std::wstring& value) {
	const std::wstring name(key);
	const auto bytes = static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t));
	if (RegSetKeyValueW(HKEY_CURRENT_USER, STORE, name.c_str(), REG_SZ, value.c_str(), bytes) != ERROR_SUCCESS) return false;
	return key != COLOR_SCHEME || applyColorScheme(value);
}

bool read(std::wstring_view key) {
	if (key == COLOR_SCHEME) {
		DWORD light = 1;
		if (readDword(PERSONALIZE, L"AppsUseLightTheme", light)) {
			std::fputs(light == 0 ? "'prefer-dark'\n" : "'prefer-light'\n", stdout);
			return true;
		}
	}
	const std::wstring name(key);
	DWORD size = 0;
	if (RegGetValueW(HKEY_CURRENT_USER, STORE, name.c_str(), RRF_RT_REG_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS)
		return true;
	std::wstring value(size / sizeof(wchar_t), L'\0');
	if (RegGetValueW(HKEY_CURRENT_USER, STORE, name.c_str(), RRF_RT_REG_SZ, nullptr, value.data(), &size) != ERROR_SUCCESS)
		return false;
	value.resize(wcslen(value.c_str()));
	std::fwprintf(stdout, L"%ls\n", value.c_str());
	return true;
}

bool reset(std::wstring_view key) {
	const std::wstring name(key);
	const auto status = RegDeleteKeyValueW(HKEY_CURRENT_USER, STORE, name.c_str());
	return status == ERROR_SUCCESS || status == ERROR_FILE_NOT_FOUND;
}

bool validKey(std::wstring_view key) { return key.size() > 1 && key.front() == L'/' && key.back() != L'/'; }

}

int wmain(int argc, wchar_t** argv) {
	if (argc < 2) {
		std::fputs("Usage: dconf read KEY | write KEY VALUE | reset KEY\n", stderr);
		return 1;
	}
	const std::wstring_view command = argv[1];
	if (command == L"read" && argc == 3 && validKey(argv[2])) return read(argv[2]) ? 0 : 1;
	if (command == L"write" && argc == 4 && validKey(argv[2])) return write(argv[2], argv[3]) ? 0 : 1;
	if (command == L"reset" && argc >= 3) return reset(argv[argc - 1]) ? 0 : 1;
	if (command == L"help" || command == L"--help") {
		std::puts("Usage: dconf read KEY | write KEY VALUE | reset KEY");
		return 0;
	}
	std::fputs("dconf: unsupported command\n", stderr);
	return 1;
}
