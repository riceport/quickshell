#pragma once

#include <qlist.h>
#include <qobject.h>
#include <qstandardpaths.h>
#include <qstring.h>
#include <qstringlist.h>
#include <qurl.h>

namespace qs::windows {

class LinuxStandardPaths: public QObject {
	Q_OBJECT;

public:
	enum StandardLocation {
		DesktopLocation,
		DocumentsLocation,
		FontsLocation,
		ApplicationsLocation,
		MusicLocation,
		MoviesLocation,
		PicturesLocation,
		TempLocation,
		HomeLocation,
		AppLocalDataLocation,
		CacheLocation,
		GenericDataLocation,
		RuntimeLocation,
		ConfigLocation,
		DownloadLocation,
		GenericCacheLocation,
		GenericConfigLocation,
		AppDataLocation,
		AppConfigLocation,
		PublicShareLocation,
		TemplatesLocation,
		StateLocation,
		GenericStateLocation,
	};
	Q_ENUM(StandardLocation);

	enum LocateOption {
		LocateFile = 0x0,
		LocateDirectory = 0x1,
	};
	Q_ENUM(LocateOption);

	explicit LinuxStandardPaths(QObject* parent = nullptr): QObject(parent) {}

	Q_INVOKABLE [[nodiscard]] QString displayName(int type) const;
	Q_INVOKABLE [[nodiscard]] QUrl findExecutable(const QString& executableName, const QStringList& paths = QStringList()) const;
	Q_INVOKABLE [[nodiscard]] QUrl locate(int type, const QString& fileName, int options = LocateFile) const;
	Q_INVOKABLE [[nodiscard]] QList<QUrl> locateAll(int type, const QString& fileName, int options = LocateFile) const;
	Q_INVOKABLE [[nodiscard]] QList<QUrl> standardLocations(int type) const;
	Q_INVOKABLE [[nodiscard]] QUrl writableLocation(int type) const;

	[[nodiscard]] static QStringList locations(int type);
	static void registerForLinuxShells();
};

} // namespace qs::windows
