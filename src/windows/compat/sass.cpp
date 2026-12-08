#include <windows.h>

#include <cstdio>
#include <string>
#include <string_view>

namespace {

std::wstring_view argumentsAfterProgram(std::wstring_view line) {
	size_t i = 0;
	if (!line.empty() && line[0] == L'"') {
		i = line.find(L'"', 1);
		i = i == std::wstring_view::npos ? line.size() : i + 1;
	} else {
		while (i < line.size() && line[i] != L' ' && line[i] != L'\t') ++i;
	}
	return line.substr(i);
}

}

int wmain() {
	std::wstring self(MAX_PATH, L'\0');
	for (;;) {
		const auto length = GetModuleFileNameW(nullptr, self.data(), static_cast<DWORD>(self.size()));
		if (length == 0) return 1;
		if (length < self.size()) {
			self.resize(length);
			break;
		}
		self.resize(self.size() * 2);
	}
	const auto bin = self.substr(0, self.find_last_of(L"\\/"));
	const auto root = bin.substr(0, bin.find_last_of(L"\\/"));
	const auto dart = root + L"\\opt\\dart-sass\\src\\dart.exe";
	const auto snapshot = root + L"\\opt\\dart-sass\\src\\sass.snapshot";
	if (GetFileAttributesW(dart.c_str()) == INVALID_FILE_ATTRIBUTES) {
		std::fputs("sass: dart-sass is not installed in Riceport\n", stderr);
		return 127;
	}

	auto command = L'"' + dart + L"\" \"" + snapshot + L'"' + std::wstring(argumentsAfterProgram(GetCommandLineW()));
	STARTUPINFOW startup {};
	startup.cb = sizeof(startup);
	PROCESS_INFORMATION process {};
	if (!CreateProcessW(dart.c_str(), command.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &startup, &process)) {
		std::fputs("sass: could not start dart-sass\n", stderr);
		return 127;
	}
	CloseHandle(process.hThread);
	WaitForSingleObject(process.hProcess, INFINITE);
	DWORD code = 1;
	GetExitCodeProcess(process.hProcess, &code);
	CloseHandle(process.hProcess);
	return static_cast<int>(code);
}
