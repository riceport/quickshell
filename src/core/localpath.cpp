#include "localpath.hpp"

#include <qstring.h>
#include <qurl.h>

#ifdef _WIN32
#include "runtime.hpp"
#endif

namespace qs {

#ifdef _WIN32

namespace runtime = riceport::runtime;

QString linuxRoot() { return runtime::linuxRoot(); }

bool isVirtualLinuxPath(const QString& path) { return runtime::isVirtualPath(path); }

QString localPath(const QString& path) { return runtime::localPath(path); }

bool readVirtualLinuxFile(const QString& path, QByteArray& data) { return runtime::readVirtualFile(path, data); }

QProcessEnvironment linuxEnvironment(const QProcessEnvironment& base) { return runtime::linuxEnvironment(base); }

QString linuxEnvironmentValue(const QString& name) { return runtime::environmentValue(name); }

void preferNativeBackends(QProcessEnvironment& env) { runtime::preferNativeBackends(env); }

void resolveLinuxCommand(QString& program, QStringList& arguments, const QProcessEnvironment& env) {
	runtime::resolveCommand(program, arguments, env);
}

void prepareLinuxCommand(QProcess& process, QString& program, QStringList& arguments) {
	runtime::prepareCommand(process, program, arguments);
}

#else

QString localPath(const QString& path) {
	return path.startsWith(QStringLiteral("file://")) ? path.sliced(7) : path;
}

#endif

} // namespace qs
