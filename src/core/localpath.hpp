#pragma once

#include <qbytearray.h>
#include <qprocess.h>
#include <qstringlist.h>
#include <qstring.h>

namespace qs {

[[nodiscard]] QString localPath(const QString& path);

#ifdef _WIN32
[[nodiscard]] QString linuxRoot();
[[nodiscard]] bool isVirtualLinuxPath(const QString& path);
[[nodiscard]] bool readVirtualLinuxFile(const QString& path, QByteArray& data);
[[nodiscard]] QProcessEnvironment linuxEnvironment(const QProcessEnvironment& base);
void preferNativeBackends(QProcessEnvironment& env);
[[nodiscard]] QString linuxEnvironmentValue(const QString& name);
void resolveLinuxCommand(QString& program, QStringList& arguments, const QProcessEnvironment& env);
void prepareLinuxCommand(QProcess& process, QString& program, QStringList& arguments);
#endif

} // namespace qs
