#include <windows.h>

#include <array>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

namespace {

std::wstring linuxArgument(std::wstring argument) {
	constexpr std::array dirs {L"bin", L"dev", L"etc", L"home", L"lib", L"mnt", L"opt", L"proc", L"root",
	                           L"run", L"sbin", L"srv", L"sys", L"tmp", L"usr", L"var"};
	if (argument.size() < 2 || argument[0] != L'\\' || argument[1] == L'\\') return argument;
	const auto end = argument.find(L'\\', 1);
	const auto first = std::wstring_view(argument).substr(1, end == std::wstring::npos ? std::wstring::npos : end - 1);
	for (const auto* dir: dirs) {
		if (first != dir) continue;
		for (auto& c: argument) {
			if (c == L'\\') c = L'/';
		}
		break;
	}
	return argument;
}

std::wstring quote(const std::wstring& argument) {
	if (!argument.empty() && argument.find_first_of(L" \t\"") == std::wstring::npos) return argument;
	std::wstring quoted = L"\"";
	size_t backslashes = 0;
	for (const auto c: argument) {
		if (c == L'\\') {
			++backslashes;
			continue;
		}
		quoted.append(c == L'"' ? backslashes * 2 + 1 : backslashes, L'\\');
		backslashes = 0;
		quoted += c;
	}
	quoted.append(backslashes * 2, L'\\');
	quoted += L'"';
	return quoted;
}

std::wstring findProgram(const std::wstring& name) {
	std::wstring found(MAX_PATH, L'\0');
	for (const auto* extension: {L".exe", L".com", L".bat", L".cmd", static_cast<const wchar_t*>(nullptr)}) {
		const auto length = SearchPathW(nullptr, name.c_str(), extension, static_cast<DWORD>(found.size()), found.data(), nullptr);
		if (length > 0 && length < found.size()) {
			found.resize(length);
			return found;
		}
	}
	return {};
}

}

int wmain(int argc, wchar_t** argv) {
	int i = 1;
	for (; i < argc; ++i) {
		const std::wstring_view arg = argv[i];
		if (arg == L"--") {
			++i;
			break;
		}
		if (arg.size() < 2 || arg[0] != L'-') break;
		if (arg == L"-u" || arg == L"-g" || arg == L"-p" || arg == L"-C" || arg == L"-h" || arg == L"-D" || arg == L"-r"
		    || arg == L"-t" || arg == L"-U" || arg == L"-T")
		{
			++i;
		}
	}
	if (i >= argc) {
		std::fputs("usage: sudo [-n] command [args...]\n", stderr);
		return 1;
	}

	const auto program = findProgram(argv[i]);
	if (program.empty()) {
		std::fwprintf(stderr, L"sudo: %ls: command not found\n", argv[i]);
		return 1;
	}
	std::wstring command = quote(program);
	for (int j = i + 1; j < argc; ++j) command += L' ' + quote(linuxArgument(argv[j]));

	STARTUPINFOW startup {};
	startup.cb = sizeof(startup);
	PROCESS_INFORMATION process {};
	if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &startup, &process)) {
		std::fwprintf(stderr, L"sudo: unable to run %ls\n", argv[i]);
		return 1;
	}
	CloseHandle(process.hThread);
	WaitForSingleObject(process.hProcess, INFINITE);
	DWORD code = 1;
	GetExitCodeProcess(process.hProcess, &code);
	CloseHandle(process.hProcess);
	return static_cast<int>(code);
}
