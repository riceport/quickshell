#include "terminal_theme.hpp"

#include <qcoreapplication.h>
#include <qdatetime.h>
#include <qdir.h>
#include <qfile.h>
#include <qfileinfo.h>
#include <qfilesystemwatcher.h>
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
		for (const auto& file: sequenceFiles()) {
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
		if (newest.isEmpty() || newestTime == this->appliedTime) return;

		QFile source(newest);
		if (!source.open(QIODevice::ReadOnly)) return;
		const auto scheme = schemeFromSequences(source.readAll());
		if (scheme.isEmpty()) return;
		this->appliedTime = newestTime;

		const auto settingsFiles = terminalSettingsFiles();
		QJsonArray profiles;
		for (const auto& guid: profileGuids(settingsFiles)) {
			profiles.append(QJsonObject {{"updates", guid}, {"colorScheme", SCHEME_NAME}});
		}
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
	QDateTime appliedTime;
};

} // namespace

void startTerminalTheme() {
	static auto* theme = new TerminalTheme();
	Q_UNUSED(theme);
}

} // namespace qs::windows
