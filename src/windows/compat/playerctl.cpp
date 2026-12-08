#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cwchar>
#include <cwctype>
#include <optional>
#include <string>
#include <vector>

#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Media.h>

using namespace winrt::Windows::Media::Control;
using winrt::Windows::Media::MediaPlaybackAutoRepeatMode;

namespace {

void writeUtf8(FILE* stream, const std::wstring& text) {
	if (text.empty()) return;
	const auto size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
	std::string bytes(static_cast<size_t>(size), '\0');
	WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), bytes.data(), size, nullptr, nullptr);
	std::fwrite(bytes.data(), 1, bytes.size(), stream);
}

void out(const std::wstring& line) { writeUtf8(stdout, line + L"\n"); }

int fail(const std::wstring& message) {
	writeUtf8(stderr, message + L"\n");
	return 1;
}

std::wstring lower(std::wstring text) {
	std::transform(text.begin(), text.end(), text.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
	return text;
}

std::wstring nameForAumid(const std::wstring& aumid) {
	struct Known {
		const wchar_t* aumid;
		const wchar_t* name;
	};
	static const Known known[] = {
	    {L"Spotify.exe", L"spotify"},
	    {L"Spotify", L"spotify"},
	    {L"MSEdge", L"msedge"},
	    {L"Microsoft.MicrosoftEdge_8wekyb3d8bbwe!MicrosoftEdge", L"msedge"},
	    {L"MicrosoftEdge.exe", L"msedge"},
	    {L"msedge.exe", L"msedge"},
	    {L"308046B0AF4A39CB", L"firefox"},
	    {L"firefox.exe", L"firefox"},
	    {L"chrome.exe", L"google-chrome"},
	    {L"Google.Chrome", L"google-chrome"},
	    {L"Microsoft.ZuneMusic_8wekyb3d8bbwe!Microsoft.ZuneMusic", L"mediaplayer"},
	    {L"Microsoft.Media.Player_8wekyb3d8bbwe!App", L"mediaplayer"},
	    {L"WMPlayerApp.exe", L"wmplayer"},
	};
	for (const auto& entry: known) {
		if (aumid == entry.aumid) return entry.name;
	}
	auto name = aumid;
	if (name.size() > 4 && lower(name.substr(name.size() - 4)) == L".exe") name.resize(name.size() - 4);
	return lower(name);
}

struct Player {
	GlobalSystemMediaTransportControlsSession session {nullptr};
	std::wstring name;
};

bool nameMatches(const std::wstring& name, const std::wstring& wanted) {
	const auto w = lower(wanted);
	if (w == L"%any") return true;
	return name == w || name.starts_with(w + L".");
}

std::vector<std::wstring> splitNames(const std::wstring& text) {
	std::vector<std::wstring> names;
	size_t start = 0;
	while (start <= text.size()) {
		const auto comma = text.find(L',', start);
		auto part = text.substr(start, comma == std::wstring::npos ? std::wstring::npos : comma - start);
		if (!part.empty()) names.push_back(part);
		if (comma == std::wstring::npos) break;
		start = comma + 1;
	}
	return names;
}

std::wstring statusText(const GlobalSystemMediaTransportControlsSession& session) {
	switch (session.GetPlaybackInfo().PlaybackStatus()) {
	case GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing: return L"Playing";
	case GlobalSystemMediaTransportControlsSessionPlaybackStatus::Paused: return L"Paused";
	default: return L"Stopped";
	}
}

long long positionMicros(const GlobalSystemMediaTransportControlsSession& session) {
	const auto timeline = session.GetTimelineProperties();
	auto ticks = timeline.Position().count();
	const auto info = session.GetPlaybackInfo();
	if (info.PlaybackStatus() == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing) {
		const auto updated = timeline.LastUpdatedTime();
		if (updated.time_since_epoch().count() > 0) {
			const auto elapsed = winrt::clock::now() - updated;
			double rate = 1.0;
			if (const auto r = info.PlaybackRate()) rate = r.Value();
			if (elapsed.count() > 0) ticks += static_cast<long long>(static_cast<double>(elapsed.count()) * rate);
		}
	}
	const auto end = timeline.EndTime().count();
	if (end > 0 && ticks > end) ticks = end;
	if (ticks < 0) ticks = 0;
	return ticks / 10;
}

long long lengthMicros(const GlobalSystemMediaTransportControlsSession& session) {
	const auto timeline = session.GetTimelineProperties();
	const auto length = timeline.EndTime().count() - timeline.StartTime().count();
	return length > 0 ? length / 10 : 0;
}

struct Metadata {
	std::vector<std::pair<std::wstring, std::wstring>> entries;

	[[nodiscard]] std::optional<std::wstring> get(const std::wstring& key) const {
		for (const auto& [k, v]: this->entries) {
			if (k == key) return v;
		}
		return {};
	}
};

Metadata readMetadata(const Player& player) {
	Metadata data;
	data.entries.emplace_back(L"mpris:trackid", L"/org/mpris/MediaPlayer2/" + player.name + L"/track");
	if (const auto length = lengthMicros(player.session); length > 0)
		data.entries.emplace_back(L"mpris:length", std::to_wstring(length));
	try {
		const auto props = player.session.TryGetMediaPropertiesAsync().get();
		if (props) {
			auto add = [&](const wchar_t* key, const winrt::hstring& value) {
				if (!value.empty()) data.entries.emplace_back(key, std::wstring(value));
			};
			add(L"xesam:title", props.Title());
			add(L"xesam:artist", props.Artist());
			add(L"xesam:album", props.AlbumTitle());
			add(L"xesam:albumArtist", props.AlbumArtist());
			if (props.TrackNumber() > 0) data.entries.emplace_back(L"xesam:trackNumber", std::to_wstring(props.TrackNumber()));
		}
	} catch (const winrt::hresult_error&) {
	}
	return data;
}

std::wstring formatDuration(long long micros) {
	auto seconds = micros / 1000000;
	const auto hours = seconds / 3600;
	const auto minutes = (seconds / 60) % 60;
	seconds %= 60;
	wchar_t buffer[32];
	if (hours > 0) std::swprintf(buffer, 32, L"%lld:%02lld:%02lld", hours, minutes, seconds);
	else std::swprintf(buffer, 32, L"%lld:%02lld", minutes, seconds);
	return buffer;
}

std::wstring loopText(const GlobalSystemMediaTransportControlsSession& session) {
	const auto mode = session.GetPlaybackInfo().AutoRepeatMode();
	if (!mode) return L"None";
	switch (mode.Value()) {
	case MediaPlaybackAutoRepeatMode::Track: return L"Track";
	case MediaPlaybackAutoRepeatMode::List: return L"Playlist";
	default: return L"None";
	}
}

std::wstring shuffleText(const GlobalSystemMediaTransportControlsSession& session) {
	const auto shuffle = session.GetPlaybackInfo().IsShuffleActive();
	return shuffle && shuffle.Value() ? L"On" : L"Off";
}

std::optional<std::wstring> variable(const Player& player, const Metadata& data, const std::wstring& key) {
	if (key == L"playerName") return player.name;
	if (key == L"playerInstance") return player.name;
	if (key == L"status") return statusText(player.session);
	if (key == L"position") return std::to_wstring(positionMicros(player.session));
	if (key == L"loop") return loopText(player.session);
	if (key == L"shuffle") return shuffleText(player.session) == L"On" ? L"true" : L"false";
	if (key == L"volume") return L"1.000000";
	if (auto value = data.get(key)) return value;
	if (auto value = data.get(L"xesam:" + key)) return value;
	if (auto value = data.get(L"mpris:" + key)) return value;
	return {};
}

std::wstring trim(const std::wstring& text) {
	const auto first = text.find_first_not_of(L" \t");
	if (first == std::wstring::npos) return {};
	const auto last = text.find_last_not_of(L" \t");
	return text.substr(first, last - first + 1);
}

std::wstring evaluate(const Player& player, const Metadata& data, std::wstring expr) {
	expr = trim(expr);
	if (expr.size() >= 2 && expr.front() == L'"' && expr.back() == L'"') return expr.substr(1, expr.size() - 2);
	const auto open = expr.find(L'(');
	if (open != std::wstring::npos && expr.back() == L')') {
		const auto function = trim(expr.substr(0, open));
		const auto inner = expr.substr(open + 1, expr.size() - open - 2);
		if (function == L"default") {
			const auto comma = inner.find(L',');
			const auto first = evaluate(player, data, inner.substr(0, comma));
			if (!first.empty() || comma == std::wstring::npos) return first;
			return evaluate(player, data, inner.substr(comma + 1));
		}
		const auto argument = evaluate(player, data, inner);
		if (function == L"lc") return lower(argument);
		if (function == L"uc") {
			auto upper = argument;
			std::transform(upper.begin(), upper.end(), upper.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towupper(c)); });
			return upper;
		}
		if (function == L"duration") return argument.empty() ? L"" : formatDuration(_wtoll(argument.c_str()));
		if (function == L"markup_escape") {
			std::wstring escaped;
			for (const auto c: argument) {
				if (c == L'&') escaped += L"&amp;";
				else if (c == L'<') escaped += L"&lt;";
				else if (c == L'>') escaped += L"&gt;";
				else escaped += c;
			}
			return escaped;
		}
		return argument;
	}
	return variable(player, data, expr).value_or(L"");
}

std::wstring applyFormat(const Player& player, const std::wstring& format) {
	const auto data = readMetadata(player);
	std::wstring result;
	size_t at = 0;
	while (at < format.size()) {
		const auto open = format.find(L"{{", at);
		if (open == std::wstring::npos) {
			result += format.substr(at);
			break;
		}
		const auto close = format.find(L"}}", open + 2);
		if (close == std::wstring::npos) {
			result += format.substr(at);
			break;
		}
		result += format.substr(at, open - at);
		result += evaluate(player, data, format.substr(open + 2, close - open - 2));
		at = close + 2;
	}
	return result;
}

struct Options {
	std::vector<std::wstring> players;
	std::vector<std::wstring> ignored;
	bool allPlayers = false;
	bool listAll = false;
	std::optional<std::wstring> format;
	std::vector<std::wstring> command;
};

std::optional<Options> parseOptions(int argc, wchar_t** argv) {
	Options options;
	for (int i = 1; i < argc; ++i) {
		std::wstring arg = argv[i];
		auto value = [&](const std::wstring& longName, const std::wstring& shortName) -> std::optional<std::wstring> {
			if (arg == longName || arg == shortName) {
				if (i + 1 >= argc) return std::wstring();
				return std::wstring(argv[++i]);
			}
			if (arg.starts_with(longName + L"=")) return arg.substr(longName.size() + 1);
			return {};
		};
		if (!options.command.empty()) {
			options.command.push_back(arg);
			continue;
		}
		if (auto player = value(L"--player", L"-p")) {
			for (auto& name: splitNames(*player)) options.players.push_back(name);
		} else if (auto ignore = value(L"--ignore-player", L"-i")) {
			for (auto& name: splitNames(*ignore)) options.ignored.push_back(name);
		} else if (auto format = value(L"--format", L"-f")) {
			options.format = *format;
		} else if (arg == L"--all-players" || arg == L"-a") {
			options.allPlayers = true;
		} else if (arg == L"--list-all" || arg == L"-l") {
			options.listAll = true;
		} else if (arg == L"--no-messages" || arg == L"-s") {
		} else if (arg == L"--version" || arg == L"-v") {
			out(L"v2.4.1");
			std::exit(0);
		} else if (arg == L"--help" || arg == L"-h") {
			out(L"Usage: playerctl [OPTION...] COMMAND");
			out(L"Commands: status play pause play-pause stop next previous position [OFFSET][+/-]");
			out(L"          metadata [KEY...] shuffle [On|Off|Toggle] loop [None|Track|Playlist] volume");
			std::exit(0);
		} else if (arg.starts_with(L"-") && arg.size() > 1 && !std::iswdigit(arg[1])) {
			fail(L"playerctl: unknown option " + arg);
			return {};
		} else {
			options.command.push_back(arg);
		}
	}
	return options;
}

std::vector<Player> allSessions(const GlobalSystemMediaTransportControlsSessionManager& manager) {
	std::vector<Player> players;
	std::wstring currentAumid;
	if (const auto current = manager.GetCurrentSession()) currentAumid = current.SourceAppUserModelId();
	for (const auto& session: manager.GetSessions()) {
		Player player {session, nameForAumid(std::wstring(session.SourceAppUserModelId()))};
		if (!currentAumid.empty() && session.SourceAppUserModelId() == currentAumid) players.insert(players.begin(), player);
		else players.push_back(player);
	}
	return players;
}

std::vector<Player> selectPlayers(const std::vector<Player>& sessions, const Options& options) {
	std::vector<Player> candidates;
	for (const auto& player: sessions) {
		const auto ignored = std::any_of(options.ignored.begin(), options.ignored.end(), [&](const auto& name) {
			return nameMatches(player.name, name);
		});
		if (!ignored) candidates.push_back(player);
	}
	if (options.players.empty()) {
		if (!options.allPlayers && candidates.size() > 1) candidates.resize(1);
		return candidates;
	}
	std::vector<Player> chosen;
	for (const auto& wanted: options.players) {
		for (const auto& player: candidates) {
			if (!nameMatches(player.name, wanted)) continue;
			const auto already = std::any_of(chosen.begin(), chosen.end(), [&](const auto& p) { return p.session == player.session; });
			if (!already) chosen.push_back(player);
		}
	}
	if (!options.allPlayers && chosen.size() > 1) chosen.resize(1);
	return chosen;
}

bool tried(winrt::Windows::Foundation::IAsyncOperation<bool> operation) {
	try {
		return operation.get();
	} catch (const winrt::hresult_error&) {
		return false;
	}
}

std::optional<long long> parseOffset(std::wstring text, int& direction) {
	direction = 0;
	if (text.ends_with(L"+")) direction = 1;
	else if (text.ends_with(L"-")) direction = -1;
	if (direction != 0) text.pop_back();
	wchar_t* end = nullptr;
	const auto seconds = std::wcstod(text.c_str(), &end);
	if (text.empty() || end == nullptr || *end != L'\0' || seconds < 0) return {};
	return static_cast<long long>(seconds * 10000000.0);
}

bool run(const Player& player, const Options& options) {
	const auto& command = options.command;
	const auto& name = command[0];
	const auto& session = player.session;

	if (name == L"play") return tried(session.TryPlayAsync());
	if (name == L"pause") return tried(session.TryPauseAsync());
	if (name == L"play-pause") return tried(session.TryTogglePlayPauseAsync());
	if (name == L"stop") return tried(session.TryStopAsync()) || tried(session.TryPauseAsync());
	if (name == L"next") return tried(session.TrySkipNextAsync());
	if (name == L"previous") return tried(session.TrySkipPreviousAsync());

	if (name == L"status") {
		out(options.format ? applyFormat(player, *options.format) : statusText(session));
		return true;
	}

	if (name == L"position") {
		if (command.size() < 2) {
			if (options.format) out(applyFormat(player, *options.format));
			else {
				wchar_t buffer[64];
				std::swprintf(buffer, 64, L"%.6f", static_cast<double>(positionMicros(session)) / 1000000.0);
				out(buffer);
			}
			return true;
		}
		int direction = 0;
		const auto offset = parseOffset(command[1], direction);
		if (!offset) return false;
		auto target = *offset;
		if (direction != 0) target = positionMicros(session) * 10 + direction * *offset;
		if (target < 0) target = 0;
		return tried(session.TryChangePlaybackPositionAsync(target));
	}

	if (name == L"metadata") {
		if (options.format) {
			out(applyFormat(player, *options.format));
			return true;
		}
		const auto data = readMetadata(player);
		if (command.size() > 1) {
			bool any = false;
			for (size_t i = 1; i < command.size(); ++i) {
				auto key = command[i];
				auto value = data.get(key);
				if (!value && key.find(L':') == std::wstring::npos) {
					if (key == L"title" || key == L"artist" || key == L"album") value = data.get(L"xesam:" + key);
				}
				if (value) {
					out(*value);
					any = true;
				}
			}
			return any;
		}
		for (const auto& [key, value]: data.entries) out(player.name + L" " + key + L" " + value);
		return true;
	}

	if (name == L"shuffle") {
		if (command.size() < 2) {
			out(shuffleText(session));
			return true;
		}
		const auto wanted = lower(command[1]);
		bool value = wanted == L"on";
		if (wanted == L"toggle") value = shuffleText(session) != L"On";
		else if (wanted != L"on" && wanted != L"off") return false;
		return tried(session.TryChangeShuffleActiveAsync(value));
	}

	if (name == L"loop") {
		if (command.size() < 2) {
			out(loopText(session));
			return true;
		}
		const auto wanted = lower(command[1]);
		MediaPlaybackAutoRepeatMode mode = MediaPlaybackAutoRepeatMode::None;
		if (wanted == L"track") mode = MediaPlaybackAutoRepeatMode::Track;
		else if (wanted == L"playlist") mode = MediaPlaybackAutoRepeatMode::List;
		else if (wanted != L"none") return false;
		return tried(session.TryChangeAutoRepeatModeAsync(mode));
	}

	if (name == L"volume") {
		if (command.size() < 2) {
			out(L"1.000000");
			return true;
		}
		return false;
	}

	return false;
}

bool knownCommand(const std::wstring& name) {
	static const wchar_t* names[] = {L"play", L"pause", L"play-pause", L"stop", L"next", L"previous", L"position",
	                                 L"status", L"metadata", L"shuffle", L"loop", L"volume"};
	return std::any_of(std::begin(names), std::end(names), [&](const wchar_t* n) { return name == n; });
}

}

int wmain(int argc, wchar_t** argv) {
	const auto options = parseOptions(argc, argv);
	if (!options) return 1;
	if (!options->listAll && options->command.empty()) return fail(L"playerctl: no command given (see --help)");
	if (!options->listAll && !knownCommand(options->command[0]))
		return fail(L"playerctl: unknown command " + options->command[0]);

	try {
		winrt::init_apartment(winrt::apartment_type::multi_threaded);
		const auto manager = GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get();
		const auto sessions = allSessions(manager);

		if (options->listAll) {
			if (sessions.empty()) return fail(L"No players found");
			for (const auto& player: sessions) out(player.name);
			return 0;
		}

		const auto players = selectPlayers(sessions, *options);
		if (players.empty()) return fail(L"No players found");

		bool ok = false;
		for (const auto& player: players) ok = run(player, *options) || ok;
		return ok ? 0 : 1;
	} catch (const winrt::hresult_error& error) {
		return fail(L"playerctl: " + std::wstring(error.message()));
	}
}
