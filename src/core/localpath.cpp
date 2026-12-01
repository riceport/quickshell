#include "localpath.hpp"

#include <qstring.h>
#include <qurl.h>

#ifdef _WIN32
#include <qbytearray.h>
#include <qcoreapplication.h>
#include <qdatetime.h>
#include <qdir.h>
#include <qfile.h>
#include <qfileinfo.h>
#include <qhash.h>
#include <qlist.h>
#include <qglobal.h>
#include <qstandardpaths.h>
#include <qsysinfo.h>

#include <winsock2.h>
#include <ws2ipdef.h>
#include <qt_windows.h>

#include <iphlpapi.h>
#include <netioapi.h>
#include <psapi.h>
#include <winternl.h>

#include "common.hpp"
#include "instanceinfo.hpp"
#include "linuxprofile.hpp"
#endif

namespace qs {

#ifdef _WIN32

namespace {

bool isDriveLetter(QChar c) { return c.isLetter() && c.unicode() < 128; }

} // namespace

QString linuxRoot() {
	static const QString root = [] {
		auto env = qEnvironmentVariable("RICEPORT_ROOT");
		if (!env.isEmpty()) return QDir::fromNativeSeparators(env);
		auto data = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
		return QDir(data).filePath(QStringLiteral("root"));
	}();
	return root;
}

bool isVirtualLinuxPath(const QString& path) { return path.startsWith(QStringLiteral("/proc/")); }

QString localPath(const QString& path) {
	if (path.startsWith(QStringLiteral("file://"))) return localPath(QUrl(path).toLocalFile());
	if (path.isEmpty() || path[0] != '/' || path.startsWith(QStringLiteral("//"))) return path;

	if (path.size() >= 3 && isDriveLetter(path[1]) && path[2] == ':') return path.sliced(1);
	if (path.size() >= 2 && isDriveLetter(path[1]) && (path.size() == 2 || path[2] == '/')) {
		return path[1].toUpper() + QStringLiteral(":/") + path.mid(3);
	}

	if (isVirtualLinuxPath(path)) return path;
	if (path == QStringLiteral("/dev/null")) return QStringLiteral("NUL");
	return linuxRoot() + path;
}

namespace {

qulonglong fileTimeValue(const FILETIME& time) {
	return (static_cast<qulonglong>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
}

QByteArray uptime() {
	auto ms = GetTickCount64();
	FILETIME idle {};
	FILETIME kernel {};
	FILETIME user {};
	double idleSeconds = 0;
	if (GetSystemTimes(&idle, &kernel, &user)) idleSeconds = static_cast<double>(fileTimeValue(idle)) / 1e7;
	return QByteArray::number(static_cast<double>(ms) / 1000.0, 'f', 2) + ' '
	     + QByteArray::number(idleSeconds, 'f', 2) + '\n';
}

QByteArray meminfo() {
	MEMORYSTATUSEX status {.dwLength = sizeof(MEMORYSTATUSEX)};
	GlobalMemoryStatusEx(&status);
	PERFORMANCE_INFORMATION perf {.cb = sizeof(PERFORMANCE_INFORMATION)};
	GetPerformanceInfo(&perf, sizeof(perf));

	auto kb = [](qulonglong bytes) { return QByteArray::number(bytes / 1024); };
	auto line = [](const char* name, const QByteArray& value) {
		auto label = QByteArray(name) + ':';
		return label.leftJustified(16, ' ') + value.rightJustified(8, ' ') + " kB\n";
	};

	auto cached = static_cast<qulonglong>(perf.SystemCache) * perf.PageSize;
	auto swapTotal = status.ullTotalPageFile > status.ullTotalPhys ? status.ullTotalPageFile - status.ullTotalPhys : 0;
	auto swapUsed = (status.ullTotalPageFile - status.ullAvailPageFile) > (status.ullTotalPhys - status.ullAvailPhys)
	                  ? (status.ullTotalPageFile - status.ullAvailPageFile) - (status.ullTotalPhys - status.ullAvailPhys)
	                  : 0;
	auto swapFree = swapTotal > swapUsed ? swapTotal - swapUsed : 0;

	QByteArray out;
	out += line("MemTotal", kb(status.ullTotalPhys));
	out += line("MemFree", kb(status.ullAvailPhys > cached ? status.ullAvailPhys - cached : 0));
	out += line("MemAvailable", kb(status.ullAvailPhys));
	out += line("Buffers", "0");
	out += line("Cached", kb(cached));
	out += line("SwapCached", "0");
	out += line("SwapTotal", kb(swapTotal));
	out += line("SwapFree", kb(swapFree));
	return out;
}

struct ProcessorTimes {
	LARGE_INTEGER idle;
	LARGE_INTEGER kernel;
	LARGE_INTEGER user;
	LARGE_INTEGER dpc;
	LARGE_INTEGER interrupt;
	ULONG interruptCount;
};

QByteArray stat() {
	SYSTEM_INFO info {};
	GetSystemInfo(&info);
	auto count = static_cast<int>(info.dwNumberOfProcessors);
	QList<ProcessorTimes> times(count);

	using Query = LONG(WINAPI*)(int, PVOID, ULONG, PULONG);
	static auto query = reinterpret_cast<Query>( // NOLINT
	    GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation")
	);
	constexpr int SYSTEM_PROCESSOR_PERFORMANCE_INFORMATION = 8;
	ULONG length = 0;
	if (query == nullptr
	    || query(SYSTEM_PROCESSOR_PERFORMANCE_INFORMATION, times.data(), static_cast<ULONG>(times.size() * sizeof(ProcessorTimes)), &length) != 0)
	{
		times.fill({});
	}

	auto ticks = [](const LARGE_INTEGER& value) { return static_cast<qulonglong>(value.QuadPart) / 100000; };
	auto cpuLine = [&ticks](const QByteArray& name, const ProcessorTimes& t) {
		auto idle = ticks(t.idle);
		auto kernel = ticks(t.kernel);
		auto system = kernel > idle ? kernel - idle : 0;
		auto irq = ticks(t.interrupt);
		auto softirq = ticks(t.dpc);
		system = system > irq + softirq ? system - irq - softirq : 0;
		return name + ' ' + QByteArray::number(ticks(t.user)) + " 0 " + QByteArray::number(system) + ' '
		     + QByteArray::number(idle) + " 0 " + QByteArray::number(irq) + ' ' + QByteArray::number(softirq)
		     + " 0 0 0\n";
	};

	ProcessorTimes total {};
	for (const auto& t: times) {
		total.idle.QuadPart += t.idle.QuadPart;
		total.kernel.QuadPart += t.kernel.QuadPart;
		total.user.QuadPart += t.user.QuadPart;
		total.dpc.QuadPart += t.dpc.QuadPart;
		total.interrupt.QuadPart += t.interrupt.QuadPart;
	}

	QByteArray out = cpuLine("cpu ", total);
	for (int i = 0; i < count; i++) out += cpuLine("cpu" + QByteArray::number(i), times[i]);
	out += "btime " + QByteArray::number((QDateTime::currentMSecsSinceEpoch() - static_cast<qint64>(GetTickCount64())) / 1000) + '\n';
	return out;
}

QByteArray netdev() {
	QByteArray out = "Inter-|   Receive                                                |  Transmit\n"
	                 " face |bytes    packets errs drop fifo frame compressed multicast|bytes    packets errs drop fifo colls carrier compressed\n";
	MIB_IF_TABLE2* table = nullptr;
	if (GetIfTable2(&table) != NO_ERROR || table == nullptr) return out;

	for (ULONG i = 0; i < table->NumEntries; i++) {
		const auto& row = table->Table[i];
		if (!row.InterfaceAndOperStatusFlags.HardwareInterface && row.Type != IF_TYPE_SOFTWARE_LOOPBACK) continue;
		auto name = row.Type == IF_TYPE_SOFTWARE_LOOPBACK ? QByteArray("lo")
		          : row.Type == IF_TYPE_IEEE80211     ? QByteArray("wlan") + QByteArray::number(row.InterfaceIndex)
		                                               : QByteArray("eth") + QByteArray::number(row.InterfaceIndex);
		auto num = [](qulonglong v, int w) { return QByteArray::number(v).rightJustified(w, ' '); };
		out += name.rightJustified(6, ' ') + ':' + num(row.InOctets, 8) + ' ' + num(row.InUcastPkts + row.InNUcastPkts, 7) + ' '
		     + num(row.InErrors, 4) + ' ' + num(row.InDiscards, 4) + "    0     0          0 " + num(row.InNUcastPkts, 9) + ' '
		     + num(row.OutOctets, 8) + ' ' + num(row.OutUcastPkts + row.OutNUcastPkts, 7) + ' ' + num(row.OutErrors, 4) + ' '
		     + num(row.OutDiscards, 4) + "    0     0       0          0\n";
	}
	FreeMibTable(table);
	return out;
}

QByteArray loadavg() {
	static qulonglong lastIdle = 0;
	static qulonglong lastTotal = 0;
	FILETIME idle {};
	FILETIME kernel {};
	FILETIME user {};
	double load = 0;
	SYSTEM_INFO info {};
	GetSystemInfo(&info);
	if (GetSystemTimes(&idle, &kernel, &user)) {
		auto i = fileTimeValue(idle);
		auto t = fileTimeValue(kernel) + fileTimeValue(user);
		if (lastTotal != 0 && t > lastTotal) {
			load = (1.0 - static_cast<double>(i - lastIdle) / static_cast<double>(t - lastTotal)) * info.dwNumberOfProcessors;
		}
		lastIdle = i;
		lastTotal = t;
	}
	auto v = QByteArray::number(load, 'f', 2);
	return v + ' ' + v + ' ' + v + " 1/1 1\n";
}

} // namespace

namespace {

QString nativeRoot(const QString& sub) { return QDir::toNativeSeparators(linuxRoot() + sub); }

QString windowsUser() { return qEnvironmentVariable("USERNAME"); }

QHash<QString, QString> linuxVariables() {
	static const QHash<QString, QString> variables = [] {
		auto home = QDir::toNativeSeparators(QDir::homePath());
		auto appData = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
		auto runtime = linuxRoot() + QStringLiteral("/run/user/1000");
		QDir().mkpath(runtime);
		QDir().mkpath(linuxRoot() + QStringLiteral("/tmp"));
		const auto hostName = QSysInfo::machineHostName().toUtf8();
		if (!hostName.isEmpty()) {
			const QDir etc(linuxRoot() + QStringLiteral("/etc"));
			QFile hostname(etc.filePath(QStringLiteral("hostname")));
			if (etc.exists() && hostname.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
				hostname.write(hostName + '\n');
			}
		}
		QHash<QString, QString> result {
		    {QStringLiteral("RICEPORT_ROOT"), QDir::toNativeSeparators(linuxRoot())},
		    {QStringLiteral("HOME"), home},
		    {QStringLiteral("USER"), windowsUser()},
		    {QStringLiteral("LOGNAME"), windowsUser()},
		    {QStringLiteral("SHELL"), QStringLiteral("/usr/bin/bash")},
		    {QStringLiteral("XDG_CONFIG_HOME"), QDir::toNativeSeparators(appData)},
		    {QStringLiteral("XDG_STATE_HOME"), QDir::toNativeSeparators(QStandardPaths::writableLocation(QStandardPaths::StateLocation))},
		    {QStringLiteral("XDG_CACHE_HOME"), QDir::toNativeSeparators(QStandardPaths::writableLocation(QStandardPaths::CacheLocation))},
		    {QStringLiteral("XDG_DATA_HOME"), QDir::toNativeSeparators(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/share"))},
		    {QStringLiteral("XDG_RUNTIME_DIR"), QDir::toNativeSeparators(runtime)},
		    {QStringLiteral("XDG_CURRENT_DESKTOP"), QStringLiteral("Hyprland")},
		    {QStringLiteral("XDG_SESSION_DESKTOP"), QStringLiteral("Hyprland")},
		    {QStringLiteral("XDG_SESSION_TYPE"), QStringLiteral("wayland")},
		    {QStringLiteral("WAYLAND_DISPLAY"), QStringLiteral("wayland-1")},
		    {QStringLiteral("HYPRLAND_INSTANCE_SIGNATURE"), QStringLiteral("riceport")},
		};
		const auto venv = QStringLiteral("/riceport/python-venv");
		if (QFileInfo::exists(linuxRoot() + venv + QStringLiteral("/bin/activate"))) {
			result.insert(QStringLiteral("ILLOGICAL_IMPULSE_VIRTUAL_ENV"), venv);
		}
		const auto profile = linuxProfilePaths(linuxRoot(), InstanceInfo::CURRENT.configPath);
		for (auto it = profile.cbegin(); it != profile.cend(); ++it) result.insert(it.key(), it.value());
		return result;
	}();
	return variables;
}

QStringList linuxPathDirectories() {
	return {
	    nativeRoot(QStringLiteral("/riceport/bin")),
	    nativeRoot(QStringLiteral("/usr/bin")),
	    nativeRoot(QStringLiteral("/ucrt64/bin")),
	    QDir::toNativeSeparators(QCoreApplication::applicationDirPath()),
	};
}

} // namespace

QProcessEnvironment linuxEnvironment(const QProcessEnvironment& base) {
	auto env = base;
	const auto variables = linuxVariables();
	for (auto it = variables.begin(); it != variables.end(); ++it) {
		if (!env.contains(it.key())) env.insert(it.key(), it.value());
	}
	auto path = env.value(QStringLiteral("PATH"));
	env.insert(QStringLiteral("PATH"), linuxPathDirectories().join(';') + (path.isEmpty() ? QString() : ';' + path));
	return env;
}

QString linuxEnvironmentValue(const QString& name) { return linuxVariables().value(name); }

namespace {

QString findProgram(const QString& name, const QProcessEnvironment& env) {
	if (name.contains('/') || name.contains('\\')) return {};
	auto extensions = env.value(QStringLiteral("PATHEXT"), QStringLiteral(".COM;.EXE;.BAT;.CMD")).split(';', Qt::SkipEmptyParts);
	for (const auto& dir: env.value(QStringLiteral("PATH")).split(';', Qt::SkipEmptyParts)) {
		QDir directory(dir);
		if (name.contains('.') && QFileInfo(directory.filePath(name)).isFile()) return directory.filePath(name);
		for (const auto& ext: extensions) {
			auto candidate = directory.filePath(name + ext.toLower());
			if (QFileInfo(candidate).isFile()) return candidate;
		}
	}
	return {};
}

bool isNativeProgram(const QString& path) {
	auto suffix = QFileInfo(path).suffix().toLower();
	return suffix == QStringLiteral("exe") || suffix == QStringLiteral("com") || suffix == QStringLiteral("bat")
	    || suffix == QStringLiteral("cmd");
}

} // namespace

void resolveLinuxCommand(QString& program, QStringList& arguments, const QProcessEnvironment& env) {
	for (auto& argument: arguments) {
		if (argument.size() >= 4 && argument[0] == '/' && isDriveLetter(argument[1])
		    && argument[2] == ':' && argument[3] == '/') argument.remove(0, 1);
	}
	if (auto found = findProgram(program, env); !found.isEmpty()) {
		program = found;
		return;
	}

	program = localPath(program);
	if (isNativeProgram(program) || !QFileInfo(program).isFile()) return;

	QFile script(program);
	if (!script.open(QFile::ReadOnly)) return;
	auto line = QString::fromUtf8(script.readLine(256)).trimmed();
	QStringList interpreter = {QStringLiteral("bash")};
	if (line.startsWith(QStringLiteral("#!"))) {
		auto parts = line.sliced(2).trimmed().split(' ', Qt::SkipEmptyParts);
		if (!parts.isEmpty() && parts.first().endsWith(QStringLiteral("/env"))) parts.removeFirst();
		if (!parts.isEmpty() && parts.first().startsWith(QStringLiteral("-"))) parts.removeFirst();
		if (!parts.isEmpty()) {
			parts.first() = QFileInfo(parts.first()).fileName();
			interpreter = parts;
		}
	}

	auto resolved = findProgram(interpreter.first(), env);
	if (resolved.isEmpty()) return;
	arguments = interpreter.sliced(1) + QStringList {program} + arguments;
	program = resolved;
}

void prepareLinuxCommand(QProcess& process, QString& program, QStringList& arguments) {
	auto env = process.processEnvironment();
	resolveLinuxCommand(program, arguments, env);
	const auto resolved = QDir::cleanPath(QFileInfo(program).absoluteFilePath());
	const auto inside = [&resolved](const QString& dir) {
		return resolved.startsWith(QDir::cleanPath(dir) + u'/', Qt::CaseInsensitive);
	};
	if (!QFileInfo(program).isAbsolute() || inside(linuxRoot()) || inside(QCoreApplication::applicationDirPath())) return;
	const auto& initial = Common::INITIAL_ENVIRONMENT;
	for (const auto& name: {QStringLiteral("HOME"), QStringLiteral("XDG_CONFIG_HOME"), QStringLiteral("XDG_STATE_HOME"),
	                        QStringLiteral("XDG_CACHE_HOME"), QStringLiteral("XDG_DATA_HOME")})
	{
		if (env.value(name) != linuxEnvironmentValue(name)) continue;
		if (initial.contains(name)) env.insert(name, initial.value(name));
		else env.remove(name);
	}
	process.setProcessEnvironment(env);
}

bool readVirtualLinuxFile(const QString& path, QByteArray& data) {
	if (path == QStringLiteral("/proc/uptime")) data = uptime();
	else if (path == QStringLiteral("/proc/meminfo")) data = meminfo();
	else if (path == QStringLiteral("/proc/stat")) data = stat();
	else if (path == QStringLiteral("/proc/net/dev")) data = netdev();
	else if (path == QStringLiteral("/proc/loadavg")) data = loadavg();
	else return false;
	return true;
}

#else

QString localPath(const QString& path) {
	return path.startsWith(QStringLiteral("file://")) ? path.sliced(7) : path;
}

#endif

} // namespace qs
