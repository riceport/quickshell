#pragma once

#include <qstring.h>
#include <qurl.h>

namespace qs {

inline QString localPath(const QString& path) {
#ifdef _WIN32
	if (path.startsWith("file://")) return QUrl(path).toLocalFile();
	if (path.size() >= 3 && path[0] == '/' && path[1].isLetter() && path[2] == ':') return path.sliced(1);
	return path;
#else
	return path.startsWith("file://") ? path.sliced(7) : path;
#endif
}

} // namespace qs
