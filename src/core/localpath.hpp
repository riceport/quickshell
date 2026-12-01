#pragma once

#include <qbytearray.h>
#include <qstring.h>

namespace qs {

[[nodiscard]] QString localPath(const QString& path);

#ifdef _WIN32
[[nodiscard]] QString linuxRoot();
[[nodiscard]] bool isVirtualLinuxPath(const QString& path);
[[nodiscard]] bool readVirtualLinuxFile(const QString& path, QByteArray& data);
#endif

} // namespace qs
