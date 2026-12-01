#pragma once

#include <qhash.h>
#include <qstring.h>

namespace qs {

QHash<QString, QString> linuxProfilePaths(const QString& root, const QString& configPath);

}
