#include "notify_send_protocol.hpp"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace qs::windows::services::notifications;

int fail(const char* message) {
	std::fprintf(stderr, "notify-send: %s\n", message);
	return 1;
}

void appendJsonString(std::string& payload, std::wstring_view value) {
	constexpr char hex[] = "0123456789abcdef";
	payload += '"';
	for (auto ch: value) {
		if (ch == L'"' || ch == L'\\') {
			payload += '\\';
			payload += static_cast<char>(ch);
		} else if (ch >= 32 && ch < 127) {
			payload += static_cast<char>(ch);
		} else {
			payload += "\\u";
			for (int shift = 12; shift >= 0; shift -= 4) payload += hex[(ch >> shift) & 15];
		}
	}
	payload += '"';
}

const NotifySendOption* findOption(std::wstring_view name, bool isLong) {
	for (const auto& option: NOTIFY_SEND_OPTIONS) {
		if (!isLong) {
			if (name.size() == 1 && name[0] == option.shortName) return &option;
			continue;
		}
		const std::string_view candidate = option.longName;
		if (name.size() != candidate.size()) continue;
		if (std::equal(name.begin(), name.end(), candidate.begin())) return &option;
	}
	return nullptr;
}

}

int wmain(int argc, wchar_t** argv) {
	std::vector<std::wstring_view> text;
	std::vector<std::wstring_view> options;
	bool parseOptions = true;
	bool printId = false;
	for (int i = 1; i < argc; ++i) {
		const std::wstring_view arg = argv[i];
		if (parseOptions && arg == L"--") {
			parseOptions = false;
		} else if (parseOptions && (arg == L"--help" || arg == L"-?")) {
			std::puts("Usage: notify-send [OPTIONS] SUMMARY [BODY]\n"
			          "  -a, --app-name=NAME       Set the application name\n"
			          "  -u, --urgency=LEVEL       Set the urgency\n"
			          "  -t, --expire-time=MS      Set the timeout\n"
			          "  -i, --icon=ICON           Set the notification icon\n"
			          "  -c, --category=CATEGORY   Set the category\n"
			          "  -h, --hint=TYPE:NAME:VALUE\n"
			          "  -e, --transient           Mark the notification as transient\n"
			          "  -p, --print-id            Print the notification ID\n"
			          "  -r, --replace-id=ID       Replace a notification");
			return 0;
		} else if (parseOptions && arg.size() > 1 && arg.front() == L'-') {
			const bool isLong = arg.starts_with(L"--");
			const auto delimiter = isLong ? arg.find(L'=') : 2;
			const auto* option = findOption(isLong ? arg.substr(2, delimiter == arg.npos ? arg.npos : delimiter - 2)
			                                      : arg.substr(1, 1), isLong);
			if (option == nullptr) return fail("unknown option");
			if (option->shortName == 'w' || option->shortName == 'A') return fail("waiting for actions is unavailable");
			const bool inlineValue = delimiter < arg.size();
			if (inlineValue && !option->takesValue) return fail("unexpected option value");
			if (option->shortName == 'p') printId = true;
			options.push_back(arg);
			if (option->takesValue && !inlineValue) {
				if (++i == argc) return fail("missing option value");
				options.emplace_back(argv[i]);
			}
		} else {
			text.push_back(arg);
		}
	}
	if (text.empty() || text.size() > 2) return fail("expected a summary and optional body");

	std::string payload = "[";
	appendJsonString(payload, text.front());
	payload += ',';
	appendJsonString(payload, text.size() == 2 ? text.back() : std::wstring_view());
	for (auto option: options) {
		payload += ',';
		appendJsonString(payload, option);
	}
	payload += ']';
	if (payload.size() > MAXDWORD) return fail("notification is too large");

	auto* owner = FindWindowExW(HWND_MESSAGE, nullptr, NOTIFICATION_BUS_CLASS, nullptr);
	if (owner == nullptr) return fail("Riceport notification service is unavailable");
	COPYDATASTRUCT message {NOTIFY_SEND_MAGIC, static_cast<DWORD>(payload.size()), payload.data()};
	DWORD_PTR id = 0;
	if (!SendMessageTimeoutW(owner, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&message),
	                         SMTO_ABORTIFHUNG | SMTO_BLOCK, 2000, &id) || id == 0) {
		return fail("notification could not be delivered");
	}
	if (printId) std::printf("%lu\n", static_cast<unsigned long>(id));
	return 0;
}
