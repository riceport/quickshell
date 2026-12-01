#include "shell_bridge_impl.hpp"

#include <cstdint>
#include <functional>
#include <utility>

#include <qbytearray.h>
#include <qdir.h>
#include <qhash.h>
#include <qlist.h>
#include <qlogging.h>
#include <qloggingcategory.h>
#include <qprocess.h>
#include <qregularexpression.h>
#include <qset.h>
#include <qstring.h>
#include <qt_windows.h>

#include "../core/common.hpp"
#include "../core/localpath.hpp"
#include "desktopentry_backend.hpp"
#include "hotkeys.hpp"
#include "input_mask.hpp"
#include "screen_zoom.hpp"
#include "shell_bridge.hpp"
#include "util.hpp"

#include <shellapi.h>

namespace qs::windows {

namespace {
Q_LOGGING_CATEGORY(logDispatch, "quickshell.hyprland.dispatch", QtWarningMsg);

std::function<void(const QByteArray&, const QByteArray&)> eventPublisher; // NOLINT

void launchCommandLine(const QString& line) {
	auto commandLine = line.toStdWString();
	auto home = QDir::toNativeSeparators(QDir::homePath()).toStdWString();

	STARTUPINFOW startup {};
	startup.cb = sizeof(startup);
	PROCESS_INFORMATION process {};

	auto ok = CreateProcessW(
	    nullptr,
	    commandLine.data(),
	    nullptr,
	    nullptr,
	    FALSE,
	    CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP | CREATE_UNICODE_ENVIRONMENT,
	    nullptr,
	    home.c_str(),
	    &startup,
	    &process
	);

	if (ok) {
		CloseHandle(process.hProcess);
		CloseHandle(process.hThread);
		return;
	}

	QString file;
	QString params;

	if (line.startsWith('"')) {
		auto end = line.indexOf('"', 1);
		file = line.mid(1, end - 1);
		if (end != -1) params = line.mid(end + 1).trimmed();
	} else {
		auto space = line.indexOf(' ');
		file = space == -1 ? line : line.left(space);
		if (space != -1) params = line.mid(space + 1).trimmed();
	}

	auto wfile = file.toStdWString();
	auto wparams = params.toStdWString();

	auto result = ShellExecuteW(
	    nullptr,
	    L"open",
	    wfile.c_str(),
	    params.isEmpty() ? nullptr : wparams.c_str(),
	    home.c_str(),
	    SW_SHOWNORMAL
	);

	if (reinterpret_cast<INT_PTR>(result) <= 32) {
		qCWarning(logDispatch) << "exec failed for" << line << "error"
		                       << reinterpret_cast<INT_PTR>(result);
	}
}

void prepareShellCommand(QProcess& process, const QString& command, const QHash<QString, QString>& environment) {
	auto env = linuxEnvironment(Common::INITIAL_ENVIRONMENT);
	for (auto it = environment.cbegin(); it != environment.cend(); ++it) env.insert(it.key(), it.value());
	process.setProcessEnvironment(env);
	QString program = QStringLiteral("bash");
	QStringList arguments {QStringLiteral("-c"), command};
	prepareLinuxCommand(process, program, arguments);
	process.setProgram(program);
	process.setArguments(arguments);
	process.setWorkingDirectory(env.value(QStringLiteral("HOME")));
	process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args) {
		args->flags &= ~static_cast<DWORD>(CREATE_NEW_CONSOLE);
		args->flags |= CREATE_NO_WINDOW;
	});
}

HANDLE sessionJob() {
	static auto* job = [] {
		auto* handle = CreateJobObjectW(nullptr, nullptr);
		if (handle == nullptr) return handle;
		JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits {};
		limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
		SetInformationJobObject(handle, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
		return handle;
	}();
	return job;
}

QString quoteArgument(const QString& argument) {
	if (!argument.isEmpty() && !argument.contains(QRegularExpression(QStringLiteral(R"([\s"])")))) return argument;
	QString quoted = QStringLiteral("\"");
	qsizetype backslashes = 0;
	for (const auto c: argument) {
		if (c == '\\') {
			++backslashes;
			continue;
		}
		if (c == '"') quoted += QString(backslashes * 2 + 1, '\\');
		else quoted += QString(backslashes, '\\');
		backslashes = 0;
		quoted += c;
	}
	quoted += QString(backslashes * 2, '\\');
	quoted += '"';
	return quoted;
}

bool spawnProcess(const QProcess& process, bool session) {
	auto commandLine = quoteArgument(QDir::toNativeSeparators(process.program()));
	for (const auto& argument: process.arguments()) commandLine += ' ' + quoteArgument(argument);
	std::wstring environment;
	for (const auto& entry: process.processEnvironment().toStringList()) environment += entry.toStdWString() + L'\0';
	environment += L'\0';
	auto command = commandLine.toStdWString();
	const auto directory = QDir::toNativeSeparators(process.workingDirectory()).toStdWString();

	STARTUPINFOW startup {};
	startup.cb = sizeof(startup);
	PROCESS_INFORMATION info {};
	const auto flags = CREATE_SUSPENDED | CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT | CREATE_NEW_PROCESS_GROUP;
	if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, flags, environment.data(),
	                    directory.empty() ? nullptr : directory.c_str(), &startup, &info))
	{
		return false;
	}
	if (auto* job = session ? sessionJob() : nullptr) AssignProcessToJobObject(job, info.hProcess);
	ResumeThread(info.hThread);
	CloseHandle(info.hThread);
	CloseHandle(info.hProcess);
	return true;
}

class QuickshellBridge: public ShellBridge {
public:

	void noteWindowExe(const QString& appId, const QString& exePath) override {
		WindowsDesktopEntryBackend::noteWindowExe(appId, exePath);
	}

	bool isShellWindow(HWND hwnd) override { return isOwnProcessWindow(hwnd); }

	void triggerGlobal(const QString& name) override {
		hotkeys::HotkeyManager::instance()->triggerGlobal(name);
	}

	void exec(const QString& commandLine) override {
		runLauncher([commandLine]() { launchCommandLine(commandLine); });
	}

	void screenZoom(const QString& action) override {
		if (action == "in" || action == "out") adjustScreenZoom(action == "in");
		else if (action == "reset") resetScreenZoom();
	}

	void submap(const QString& name) override {
		auto* hotkeys = hotkeys::HotkeyManager::instance();
		hotkeys->setPassthrough(name.trimmed() != "reset" && !hotkeys->passthrough());
	}

	void publishEvent(const QByteArray& name, const QByteArray& data) override {
		if (eventPublisher) eventPublisher(name, data);
	}

	void spawn(const QString& command, const QHash<QString, QString>& environment, bool session) override {
		QProcess process;
		prepareShellCommand(process, command, environment);
		if (!spawnProcess(process, session)) qCWarning(logDispatch) << "Could not start" << command;
	}

	int run(const QString& command, const QHash<QString, QString>& environment) override {
		QProcess process;
		prepareShellCommand(process, command, environment);
		process.setStandardInputFile(QProcess::nullDevice());
		process.start();
		if (!process.waitForFinished(30000)) {
			process.kill();
			return -1;
		}
		return process.exitStatus() == QProcess::NormalExit ? process.exitCode() : -1;
	}

	QString environmentValue(const QString& name) override { return linuxEnvironmentValue(name); }
};

} // namespace

void installShellBridge() {
	static auto* bridge = new QuickshellBridge();
	ShellBridge::install(bridge);
}

void setEventPublisher(std::function<void(const QByteArray&, const QByteArray&)> publisher) {
	eventPublisher = std::move(publisher);
}

} // namespace qs::windows
