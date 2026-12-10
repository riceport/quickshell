#include "terminal_theme.hpp"

#include <algorithm>

#include <qcoreapplication.h>
#include <qdatetime.h>
#include <qdir.h>
#include <qfile.h>
#include <qfileinfo.h>
#include <qfilesystemwatcher.h>
#include <qfontdatabase.h>
#include <qhash.h>
#include <qjsonarray.h>
#include <qjsondocument.h>
#include <qjsonobject.h>
#include <qlogging.h>
#include <qloggingcategory.h>
#include <qobject.h>
#include <qregularexpression.h>
#include <qsavefile.h>
#include <qstring.h>
#include <qstringlist.h>
#include <qtimer.h>

namespace qs::windows {

namespace {
Q_LOGGING_CATEGORY(logTerminalTheme, "quickshell.windows.terminaltheme", QtWarningMsg);

constexpr auto SCHEME_NAME = "Riceport";

const char* const ANSI_NAMES[16] = {
    "black", "red", "green", "yellow", "blue", "purple", "cyan", "white",
    "brightBlack", "brightRed", "brightGreen", "brightYellow", "brightBlue", "brightPurple", "brightCyan", "brightWhite",
};

const char* const DEFAULT_PROFILES[3] = {
    "{61c54bbd-c2c6-5271-96e7-009a87ff44bf}",
    "{0caa0dad-35be-5f56-a8ff-afceeeaa6101}",
    "{574e775e-4f2a-5b96-ac1e-a2962a402336}",
};

QString environmentPath(const char* name, const QString& fallback) {
	const auto value = qEnvironmentVariable(name);
	return QDir::fromNativeSeparators(value.isEmpty() ? fallback : value);
}

QString stateHome() {
	return environmentPath("XDG_STATE_HOME", QDir::fromNativeSeparators(qEnvironmentVariable("HOME")) + "/.local/state");
}

QStringList sequenceFiles() {
	const auto state = stateHome();
	return {
	    state + "/quickshell/user/generated/terminal/sequences.txt",
	    state + "/caelestia/sequences.txt",
	};
}

QStringList terminalSettingsFiles() {
	const auto local = environmentPath("LOCALAPPDATA", QString());
	QStringList files;
	for (const auto* package: {"Microsoft.WindowsTerminal_8wekyb3d8bbwe", "Microsoft.WindowsTerminalPreview_8wekyb3d8bbwe"}) {
		files.append(local + "/Packages/" + package + "/LocalState/settings.json");
	}
	files.append(local + "/Microsoft/Windows Terminal/settings.json");
	QStringList existing;
	for (const auto& file: files) {
		if (QFileInfo::exists(file)) existing.append(file);
	}
	return existing;
}

QString fragmentPath() {
	return environmentPath("LOCALAPPDATA", QString()) + "/Microsoft/Windows Terminal/Fragments/Riceport/riceport.json";
}

QString hexColor(const QString& value) {
	static const QRegularExpression hash(QStringLiteral(R"(#([0-9A-Fa-f]{6}))"));
	static const QRegularExpression rgb(QStringLiteral(R"(rgb:([0-9A-Fa-f]{2})/([0-9A-Fa-f]{2})/([0-9A-Fa-f]{2}))"));
	if (const auto match = hash.match(value); match.hasMatch()) return '#' + match.captured(1).toUpper();
	if (const auto match = rgb.match(value); match.hasMatch()) {
		return '#' + (match.captured(1) + match.captured(2) + match.captured(3)).toUpper();
	}
	return {};
}

QJsonObject schemeFromSequences(const QByteArray& data) {
	static const QRegularExpression osc(QStringLiteral("\x1b\\]([0-9;]+);([^\x1b\x07]*)(?:\x1b\\\\|\x07)"));
	QHash<QString, QString> colors;
	auto matches = osc.globalMatch(QString::fromUtf8(data));
	while (matches.hasNext()) {
		const auto match = matches.next();
		auto code = match.captured(1);
		auto value = match.captured(2);
		if (code == "4") {
			const auto separator = value.indexOf(';');
			if (separator < 0) continue;
			code = "4;" + value.left(separator);
			value = value.mid(separator + 1);
		}
		const auto color = hexColor(value);
		if (!color.isEmpty() && !colors.contains(code)) colors.insert(code, color);
	}

	QJsonObject scheme;
	for (int i = 0; i < 16; ++i) {
		const auto color = colors.value(QStringLiteral("4;%1").arg(i));
		if (color.isEmpty()) return {};
		scheme.insert(ANSI_NAMES[i], color);
	}
	scheme.insert("name", SCHEME_NAME);
	scheme.insert("foreground", colors.value("10", colors.value("4;7")));
	scheme.insert("background", colors.value("11", colors.value("4;0")));
	scheme.insert("cursorColor", colors.value("12", colors.value("10", colors.value("4;7"))));
	if (colors.contains("17")) scheme.insert("selectionBackground", colors.value("17"));
	return scheme;
}

QJsonDocument readTerminalSettings(const QString& path) {
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly)) return {};
	QStringList lines;
	for (const auto& line: QString::fromUtf8(file.readAll()).split('\n')) {
		if (!line.trimmed().startsWith(QStringLiteral("//"))) lines.append(line);
	}
	return QJsonDocument::fromJson(lines.join('\n').toUtf8());
}

QStringList profileGuids(const QStringList& settingsFiles) {
	QStringList guids;
	for (const auto& path: settingsFiles) {
		const auto list = readTerminalSettings(path).object().value("profiles").toObject().value("list").toArray();
		for (const auto& value: list) {
			const auto guid = value.toObject().value("guid").toString();
			if (!guid.isEmpty() && !guids.contains(guid, Qt::CaseInsensitive)) guids.append(guid);
		}
	}
	for (const auto* guid: DEFAULT_PROFILES) {
		if (!guids.contains(QString::fromLatin1(guid), Qt::CaseInsensitive)) guids.append(QString::fromLatin1(guid));
	}
	return guids;
}

// --- The dot's own terminal, as a Windows Terminal profile -------------------------------------------------
// A dot asks for foot or kitty; both open Windows Terminal (the app alias) with the profile below, which carries
// what the dot's foot.ini or kitty.conf asks for. The shell stays PowerShell; riceport-dot-terminal.ps1 gives it
// the dot's prompt and greeting.

struct DotTerminal {
	const char* name;   // the program a dot asks for
	const char* guid;   // fixed, so Windows Terminal keeps the profile across rewrites
};

constexpr DotTerminal DOT_TERMINALS[] = {
    {"foot", "{6f0e2b8a-5c31-5d1e-9a47-2f6b1c0d9e31}"},
    {"kitty", "{6f0e2b8a-5c31-5d1e-9a47-2f6b1c0d9e32}"},
};

QString configHome() {
	return environmentPath("XDG_CONFIG_HOME", QDir::fromNativeSeparators(qEnvironmentVariable("HOME")) + "/.config");
}

QString dotTerminalConfig(const QString& terminal) {
	return terminal == "foot" ? configHome() + "/foot/foot.ini" : configHome() + "/kitty/kitty.conf";
}

QString expandHome(QString path) {
	if (path.startsWith("~/")) path = QDir::fromNativeSeparators(qEnvironmentVariable("HOME")) + path.mid(1);
	return path;
}

// fontconfig matches families ignoring case and spaces, so "JetBrains Mono Nerd Font" finds "JetBrainsMono Nerd Font";
// Windows Terminal wants the installed name.
QString installedFamily(const QString& wanted) {
	const auto key = [](QString name) { return name.remove(' ').toLower(); };
	const auto target = key(wanted);
	for (const auto& family: QFontDatabase::families()) {
		if (key(family) == target) return family;
	}
	return wanted;
}

void footSettings(const QString& path, QJsonObject& profile) {
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly)) return;
	QString section = "main";
	QJsonObject font;
	for (auto line: QString::fromUtf8(file.readAll()).split('\n')) {
		line = line.trimmed();
		if (line.isEmpty() || line.startsWith('#')) continue;
		if (line.startsWith('[') && line.endsWith(']')) {
			section = line.mid(1, line.size() - 2).trimmed();
			continue;
		}
		const auto equals = line.indexOf('=');
		if (equals < 0) continue;
		const auto key = line.left(equals).trimmed();
		const auto value = line.mid(equals + 1).trimmed();
		if (section == "main" && key == "font") {
			// font=Family:size=12,Fallback
			const auto first = value.section(',', 0, 0);
			font.insert("face", installedFamily(first.section(':', 0, 0).trimmed()));
			static const QRegularExpression size(QStringLiteral(R"(size=([0-9.]+))"));
			if (const auto match = size.match(first); match.hasMatch()) font.insert("size", match.captured(1).toDouble());
		} else if (section == "main" && key == "pad") {
			// pad=HORIZONTALxVERTICAL [center]
			const auto parts = value.section(' ', 0, 0).split('x');
			if (parts.size() == 2) profile.insert("padding", parts[0] + ", " + parts[1]);
		} else if (section == "scrollback" && key == "lines") {
			profile.insert("historySize", value.toInt());
		} else if (section == "cursor" && key == "style") {
			profile.insert("cursorShape", value == "beam" ? "bar" : value == "underline" ? "underscore" : "filledBox");
		} else if ((section == "colors" || section == "colors-dark") && key == "alpha") {
			profile.insert("opacity", qRound(value.toDouble() * 100));
		}
	}
	if (!font.isEmpty()) profile.insert("font", font);
}

void kittySettings(const QString& path, QJsonObject& profile, QJsonObject& font, int depth = 0) {
	QFile file(path);
	if (depth > 4 || !file.open(QIODevice::ReadOnly)) return;
	for (auto line: QString::fromUtf8(file.readAll()).split('\n')) {
		line = line.trimmed();
		if (line.isEmpty() || line.startsWith('#')) continue;
		const auto key = line.section(QRegularExpression("\\s+"), 0, 0);
		const auto value = line.section(QRegularExpression("\\s+"), 1).trimmed();
		if (key == "include" || key == "globinclude") {
			auto included = expandHome(value);
			if (QFileInfo(included).isRelative()) included = QFileInfo(path).absolutePath() + '/' + included;
			kittySettings(included, profile, font, depth + 1);
		} else if (key == "font_family") {
			font.insert("face", installedFamily(value));
		} else if (key == "font_size") {
			font.insert("size", value.toDouble());
		} else if (key == "background_opacity") {
			profile.insert("opacity", qRound(value.toDouble() * 100));
		} else if (key == "cursor_shape") {
			profile.insert("cursorShape", value == "beam" ? "bar" : value == "underline" ? "underscore" : "filledBox");
		} else if (key == "scrollback_lines") {
			profile.insert("historySize", value.toInt());
		} else if (key == "window_padding_width" || key == "window_margin_width") {
			// kitty: one value for all sides, or top right bottom left; Windows Terminal: left, top, right, bottom.
			const auto parts = value.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);
			if (parts.size() == 1) profile.insert("padding", parts[0]);
			else if (parts.size() == 2) profile.insert("padding", parts[1] + ", " + parts[0]);
			else if (parts.size() == 4) profile.insert("padding", parts[3] + ", " + parts[0] + ", " + parts[1] + ", " + parts[2]);
		}
	}
}

QString nativePath(const QString& path) { return QDir::toNativeSeparators(path); }

QJsonArray dotTerminalProfiles() {
	const auto root = environmentPath("RICEPORT_ROOT", QString());
	const auto home = QDir::fromNativeSeparators(qEnvironmentVariable("HOME"));
	const auto script = root + "/riceport/bin/riceport-dot-terminal.ps1";
	QJsonArray profiles;
	if (root.isEmpty() || home.isEmpty() || !QFileInfo::exists(script)) return profiles;
	const auto cache = environmentPath("XDG_CACHE_HOME", home + "/.cache");
	const auto commandline = QStringLiteral(
	    R"(powershell.exe -NoLogo -NoProfile -NoExit -ExecutionPolicy Bypass -File "%1" -Root "%2" -LayerHome "%3" -Config "%4" -Cache "%5")")
	    .arg(nativePath(script), nativePath(root), nativePath(home), nativePath(configHome()), nativePath(cache));
	for (const auto& terminal: DOT_TERMINALS) {
		QJsonObject profile {
		    {"guid", terminal.guid},
		    {"name", QStringLiteral("Riceport %1").arg(terminal.name)},
		    {"commandline", commandline},
		    {"startingDirectory", nativePath(home)},
		    {"colorScheme", SCHEME_NAME},
		    // Riceport draws the blur behind the window itself.
		    {"useAcrylic", false},
		};
		const auto config = dotTerminalConfig(terminal.name);
		if (QString(terminal.name) == "foot") {
			footSettings(config, profile);
		} else {
			QJsonObject font;
			kittySettings(config, profile, font);
			if (!font.isEmpty()) profile.insert("font", font);
		}
		profiles.append(profile);
	}
	return profiles;
}

void touch(const QString& path) {
	QFile file(path);
	if (!file.open(QIODevice::ReadWrite | QIODevice::ExistingOnly)) return;
	file.setFileTime(QDateTime::currentDateTime(), QFileDevice::FileModificationTime);
}

class TerminalTheme: public QObject {
public:
	TerminalTheme(): QObject(QCoreApplication::instance()) {
		this->debounce.setSingleShot(true);
		this->debounce.setInterval(400);
		QObject::connect(&this->debounce, &QTimer::timeout, this, [this] { this->apply(); });
		QObject::connect(&this->watcher, &QFileSystemWatcher::fileChanged, this, [this] { this->schedule(); });
		QObject::connect(&this->watcher, &QFileSystemWatcher::directoryChanged, this, [this] { this->schedule(); });
		this->rewatch();
		this->debounce.start();
	}

private:
	void schedule() {
		this->rewatch();
		this->debounce.start();
	}

	void rewatch() {
		auto files = sequenceFiles();
		for (const auto& terminal: DOT_TERMINALS) files.append(dotTerminalConfig(terminal.name));
		files.append(configHome() + "/kitty"); // the folder an environment switch points elsewhere
		for (const auto& file: files) {
			const auto dir = QFileInfo(file).absolutePath();
			if (QFileInfo(dir).isDir() && !this->watcher.directories().contains(dir)) this->watcher.addPath(dir);
			if (QFileInfo::exists(file) && !this->watcher.files().contains(file)) this->watcher.addPath(file);
		}
	}

	void apply() {
		QString newest;
		QDateTime newestTime;
		for (const auto& file: sequenceFiles()) {
			const QFileInfo info(file);
			if (info.exists() && (newest.isEmpty() || info.lastModified() > newestTime)) {
				newest = file;
				newestTime = info.lastModified();
			}
		}
		if (newest.isEmpty()) return;

		QFile source(newest);
		if (!source.open(QIODevice::ReadOnly)) return;
		const auto scheme = schemeFromSequences(source.readAll());
		if (scheme.isEmpty()) return;

		const auto settingsFiles = terminalSettingsFiles();
		QJsonArray profiles;
		const auto ownProfile = [](const QString& guid) {
			return std::ranges::any_of(DOT_TERMINALS, [&guid](const DotTerminal& terminal) {
				return guid.compare(QLatin1String(terminal.guid), Qt::CaseInsensitive) == 0;
			});
		};
		for (const auto& guid: profileGuids(settingsFiles)) {
			if (!ownProfile(guid)) profiles.append(QJsonObject {{"updates", guid}, {"colorScheme", SCHEME_NAME}});
		}
		for (const auto& profile: dotTerminalProfiles()) profiles.append(profile);
		const auto fragment = QJsonDocument(QJsonObject {{"profiles", profiles}, {"schemes", QJsonArray {scheme}}})
		                          .toJson(QJsonDocument::Indented);

		const auto path = fragmentPath();
		QFile current(path);
		if (current.open(QIODevice::ReadOnly) && current.readAll() == fragment) return;
		current.close();

		QDir().mkpath(QFileInfo(path).absolutePath());
		QSaveFile output(path);
		if (!output.open(QIODevice::WriteOnly) || output.write(fragment) != fragment.size() || !output.commit()) {
			qCWarning(logTerminalTheme) << "Could not write the Windows Terminal fragment" << path;
			return;
		}
		for (const auto& settings: settingsFiles) touch(settings);
	}

	QFileSystemWatcher watcher;
	QTimer debounce;
};

} // namespace

void startTerminalTheme() {
	static auto* theme = new TerminalTheme();
	Q_UNUSED(theme);
}

} // namespace qs::windows
