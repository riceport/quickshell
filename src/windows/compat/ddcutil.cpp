#include "../system/physical_monitors.hpp"
#include "util.hpp"

#include <cstdio>
#include <fcntl.h>
#include <io.h>

#include <highlevelmonitorconfigurationapi.h>
#include <lowlevelmonitorconfigurationapi.h>
#include <qguiapplication.h>
#include <qprocess.h>
#include <qscreen.h>
#include <qstringlist.h>

namespace {

using qs::windows::sys::PhysicalMonitors;
constexpr BYTE BrightnessCode = 0x10;

int fail(const char* message) {
	std::fprintf(stderr, "ddcutil: %s\n", message);
	return 1;
}

bool readDdc(HANDLE monitor, DWORD& current, DWORD& maximum) {
	MC_VCP_CODE_TYPE type {};
	return GetVCPFeatureAndVCPFeatureReply(monitor, BrightnessCode, &type, &current, &maximum)
	    && maximum > 0;
}

struct Brightness {
	DWORD minimum = 0;
	DWORD current = 0;
	DWORD maximum = 0;
	bool ddc = false;

	bool read(HANDLE monitor) {
		this->ddc = readDdc(monitor, this->current, this->maximum);
		return this->ddc
		    || (GetMonitorBrightness(monitor, &this->minimum, &this->current, &this->maximum)
		        && this->maximum > 0);
	}
};

int softwareBrightness(const QStringList& args) {
	QStringList command;
	bool quiet = false;
	for (qsizetype i = 0; i < args.size(); ++i) {
		if (args[i] == "--quiet" || args[i] == "-q") {
			quiet = true;
		} else if (args[i] == "--class" || args[i] == "-c") {
			if (++i == args.size() || args[i] != "backlight") return fail("expected backlight class");
		} else {
			command.append(args[i]);
		}
	}
	if (command == QStringList {"--help"}) {
		std::puts("Usage: brightnessctl { g | m | s PERCENT }");
		return 0;
	}
	if (command == QStringList {"m"} || command == QStringList {"max"}) {
		std::puts("100");
		return 0;
	}
	QString request = QStringLiteral("get");
	const bool read = command == QStringList {"g"} || command == QStringList {"get"};
	if (!read) {
		if (command.size() != 2 || (command[0] != "s" && command[0] != "set")) return fail("unsupported command");
		request = command[1];
		if (request.endsWith(u'%')) request.chop(1);
		bool numeric = false;
		const auto value = request.toInt(&numeric);
		if (!numeric || value < 1 || value > 100) return fail("brightness must be between 1 and 100");
	}
	QProcess client;
	client.start(QStringLiteral("hyprctl.exe"), {QStringLiteral("riceport-brightness"), request});
	if (!client.waitForFinished(4500) || client.exitStatus() != QProcess::NormalExit || client.exitCode() != 0) {
		return fail("could not reach the shell's software brightness service");
	}
	const auto reply = client.readAllStandardOutput().trimmed();
	if (read) std::puts(reply.constData());
	else if (!quiet) std::printf("Brightness set to %s%%\n", request.toUtf8().constData());
	return 0;
}

}

int main(int argc, char** argv) {
	if (!qEnvironmentVariable("QT_QPA_PLATFORM").startsWith(QStringLiteral("windows"))) qunsetenv("QT_QPA_PLATFORM");
	qunsetenv("QT_QPA_PLATFORMTHEME");
	QGuiApplication app(argc, argv);
	_setmode(_fileno(stdout), _O_BINARY);
	if (QCoreApplication::applicationName().compare(QStringLiteral("brightnessctl"), Qt::CaseInsensitive) == 0) {
		return softwareBrightness(app.arguments().sliced(1));
	}
	QStringList command;
	qsizetype display = 1;
	const auto args = app.arguments().sliced(1);
	for (qsizetype i = 0; i < args.size(); ++i) {
		if (args[i] == "--brief") continue;
		if (args[i] == "-b" || args[i] == "--bus") {
			bool number = false;
			if (++i == args.size()) return fail("missing display number");
			display = args[i].toLongLong(&number);
			if (!number || display < 1) return fail("invalid display number");
		} else {
			command.append(args[i]);
		}
	}

	if (command == QStringList {"--help"}) {
		std::puts("Usage: ddcutil detect [--brief] | ddcutil [-b DISPLAY] getvcp 10 | ddcutil [-b DISPLAY] setvcp 10 VALUE");
		return 0;
	}

	const auto screens = app.screens();
	if (command == QStringList {"detect"}) {
		for (qsizetype i = 0; i < screens.size(); ++i) {
			PhysicalMonitors detected(qs::windows::monitorForScreen(screens[i]));
			if (detected.monitors.empty()) continue;
			Brightness brightness;
			if (!brightness.read(detected.monitors.front().hPhysicalMonitor)) continue;
			std::printf("Display %lld\n   I2C bus: /dev/i2c-%lld\n   DRM connector: card0-%s\n\n",
			            static_cast<long long>(i + 1), static_cast<long long>(i + 1),
			            screens[i]->name().toUtf8().constData());
		}
		return 0;
	}

	const bool read = command == QStringList {"getvcp", "10"};
	const bool write = command.size() == 3 && command[0] == "setvcp" && command[1] == "10";
	if (!read && !write) return fail("unsupported command");
	if (display > screens.size()) return fail("display was not found");
	PhysicalMonitors target(qs::windows::monitorForScreen(screens[display - 1]));
	if (target.monitors.empty()) return fail("DDC/CI is not available on this display");

	auto* physical = target.monitors.front().hPhysicalMonitor;
	Brightness brightness;
	if (!brightness.read(physical)) return fail("could not read display brightness");
	if (read) {
		std::printf("VCP 10 C %lu %lu\n", brightness.current, brightness.maximum);
		return 0;
	}

	bool number = false;
	const auto value = command[2].toULong(&number);
	if (!number || value < brightness.minimum || value > brightness.maximum) return fail("brightness value is outside the display range");
	const auto applied = brightness.ddc ? SetVCPFeature(physical, BrightnessCode, value)
	                                   : SetMonitorBrightness(physical, value);
	return applied ? 0 : fail("could not set display brightness");
}
