#include "linux_standardpaths.hpp"

#include <qdir.h>
#include <qfileinfo.h>
#include <qqml.h>
#include <qstandardpaths.h>

#include "runtime.hpp"

namespace qs::windows {

namespace {

constexpr auto App = "quickshell";

QString variable(const char* name) {
	return QDir::fromNativeSeparators(riceport::runtime::environmentValue(QString::fromLatin1(name)));
}

QString join(const QString& base, const QString& sub) { return QDir::cleanPath(base + u'/' + sub); }

} // namespace

QStringList LinuxStandardPaths::locations(int type) {
	const auto home = variable("HOME");
	const auto config = variable("XDG_CONFIG_HOME");
	const auto data = variable("XDG_DATA_HOME");
	const auto state = variable("XDG_STATE_HOME");
	const auto cache = variable("XDG_CACHE_HOME");
	const auto root = riceport::runtime::linuxRoot();
	const auto app = QString::fromLatin1(App);
	const QStringList systemData {join(root, QStringLiteral("usr/local/share")), join(root, QStringLiteral("usr/share"))};
	const auto systemConfig = join(root, QStringLiteral("etc/xdg"));
	const auto appendEach = [](const QStringList& bases, const QString& sub) {
		QStringList out;
		for (const auto& base: bases) out.append(join(base, sub));
		return out;
	};

	switch (static_cast<StandardLocation>(type)) {
	case DesktopLocation: return {join(home, QStringLiteral("Desktop"))};
	case DocumentsLocation: return {join(home, QStringLiteral("Documents"))};
	case FontsLocation:
		return QStringList {join(data, QStringLiteral("fonts")), join(home, QStringLiteral(".fonts"))}
		     + appendEach(systemData, QStringLiteral("fonts"));
	case ApplicationsLocation:
		return QStringList {join(data, QStringLiteral("applications"))} + appendEach(systemData, QStringLiteral("applications"));
	case MusicLocation: return {join(home, QStringLiteral("Music"))};
	case MoviesLocation: return {join(home, QStringLiteral("Videos"))};
	case PicturesLocation: return {join(home, QStringLiteral("Pictures"))};
	case TempLocation: return {join(root, QStringLiteral("tmp"))};
	case HomeLocation: return {home};
	case AppLocalDataLocation:
	case AppDataLocation: return QStringList {join(data, app)} + appendEach(systemData, app);
	case CacheLocation: return {join(cache, app)};
	case GenericDataLocation: return QStringList {data} + systemData;
	case RuntimeLocation: return {variable("XDG_RUNTIME_DIR")};
	case ConfigLocation:
	case GenericConfigLocation: return {config, systemConfig};
	case DownloadLocation: return {join(home, QStringLiteral("Downloads"))};
	case GenericCacheLocation: return {cache};
	case AppConfigLocation: return {join(config, app), join(systemConfig, app)};
	case PublicShareLocation: return {join(home, QStringLiteral("Public"))};
	case TemplatesLocation: return {join(home, QStringLiteral("Templates"))};
	case StateLocation: return {join(state, app)};
	case GenericStateLocation: return {state};
	}
	return {};
}

QString LinuxStandardPaths::displayName(int type) const {
	return QStandardPaths::displayName(static_cast<QStandardPaths::StandardLocation>(type));
}

QUrl LinuxStandardPaths::findExecutable(const QString& executableName, const QStringList& paths) const {
	auto search = paths;
	if (search.isEmpty()) {
		const auto env = riceport::runtime::linuxEnvironment(riceport::runtime::initialEnvironment());
		search = env.value(QStringLiteral("PATH")).split(u';', Qt::SkipEmptyParts);
	}
	const auto found = QStandardPaths::findExecutable(executableName, search);
	return found.isEmpty() ? QUrl() : QUrl::fromLocalFile(found);
}

QUrl LinuxStandardPaths::locate(int type, const QString& fileName, int options) const {
	const auto all = this->locateAll(type, fileName, options);
	return all.isEmpty() ? QUrl() : all.first();
}

QList<QUrl> LinuxStandardPaths::locateAll(int type, const QString& fileName, int options) const {
	QList<QUrl> found;
	for (const auto& base: LinuxStandardPaths::locations(type)) {
		const QFileInfo info(join(base, fileName));
		if ((options & LocateDirectory) ? info.isDir() : info.isFile()) found.append(QUrl::fromLocalFile(info.filePath()));
	}
	return found;
}

QList<QUrl> LinuxStandardPaths::standardLocations(int type) const {
	QList<QUrl> urls;
	for (const auto& path: LinuxStandardPaths::locations(type)) urls.append(QUrl::fromLocalFile(path));
	return urls;
}

QUrl LinuxStandardPaths::writableLocation(int type) const {
	const auto all = LinuxStandardPaths::locations(type);
	return all.isEmpty() ? QUrl() : QUrl::fromLocalFile(all.first());
}

void LinuxStandardPaths::registerForLinuxShells() {
	if (!riceport::runtime::isLinuxShell()) return;
	qmlRegisterSingletonType<LinuxStandardPaths>("QtCore", 6, 99, "StandardPaths", [](QQmlEngine*, QJSEngine*) -> QObject* {
		return new LinuxStandardPaths();
	});
}

} // namespace qs::windows
