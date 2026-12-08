#include <cstdio>
#include <limits>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>

#include <qcommandlineparser.h>
#include <qdir.h>
#include <qfileinfo.h>
#include <qguiapplication.h>
#include <qregularexpression.h>
#include <qscreen.h>
#include <qwineventnotifier.h>

#include "../recorder/recording.hpp"
#include "util.hpp"
#include "../runtime/output_names.hpp"

using namespace Qt::StringLiterals;

namespace {

constexpr auto STOP_EVENT = L"Local\\Riceport.GpuScreenRecorder.Stop";
using Handle = std::unique_ptr<std::remove_pointer_t<HANDLE>, decltype(&CloseHandle)>;

int fail(const QString& message) {
	std::fprintf(stderr, "gpu-screen-recorder: %s\n", qPrintable(message));
	return 1;
}

QRect parseRegion(const QString& text) {
	static const QRegularExpression pattern(uR"(^(\d+)x(\d+)\+(-?\d+)\+(-?\d+)$)"_s);
	const auto match = pattern.match(text.trimmed());
	if (!match.hasMatch()) return {};
	int values[4];
	for (int i = 0; i < 4; ++i) {
		bool ok = false;
		values[i] = match.captured(i + 1).toInt(&ok);
		if (!ok || values[i] == std::numeric_limits<int>::min()) return {};
	}
	const auto [width, height, x, y] = values;
	if (width <= 0 || height <= 0 || qint64(x) + width > std::numeric_limits<int>::max()
	    || qint64(y) + height > std::numeric_limits<int>::max()) return {};
	return {x, y, width, height};
}

QRect captureBounds(const QString& target, const QRect& region) {
	QRect bounds;
	for (auto* screen: QGuiApplication::screens()) {
		if (!region.isValid() && riceport::outputs::screenNamed(target) != screen) continue;
		const auto logicalScreen = screen->geometry();
		const auto area = logicalScreen.intersected(region);
		if (region.isValid() && !area.isValid()) continue;
		const auto rects = qs::windows::monitorRects(qs::windows::monitorForScreen(screen));
		if (!rects.valid) return {};
		if (!region.isValid()) return rects.monitor;
		const auto mapper = qs::windows::ScreenMapper(logicalScreen, rects.monitor, screen->devicePixelRatio());
		bounds = bounds.united(mapper.toPhysical(area).intersected(rects.monitor));
	}
	return bounds;
}

int run(QGuiApplication& app) {
	QCommandLineParser parser;
	parser.setApplicationDescription(u"Record a monitor or region to MP4."_s);
	parser.addHelpOption();
	parser.setSingleDashWordOptionMode(QCommandLineParser::ParseAsLongOptions);
	const QCommandLineOption target(u"w"_s, u"Monitor name or 'region'."_s, u"target"_s);
	const QCommandLineOption region(u"region"_s, u"Logical bounds WIDTHxHEIGHT+X+Y."_s, u"bounds"_s);
	const QCommandLineOption fps(u"f"_s, u"Recording frame rate."_s, u"fps"_s, u"30"_s);
	const QCommandLineOption audio(u"a"_s, u"Record default_output and/or default_input, joined with |."_s, u"device"_s);
	const QCommandLineOption file(u"o"_s, u"Record to this MP4 file."_s, u"file"_s);
	const QCommandLineOption stopWith(u"stop-with"_s, u"Stop and save when this process ends."_s, u"pid"_s);
	parser.addOptions({target, region, fps, audio, file, stopWith});
	parser.process(app);
	if (!parser.positionalArguments().isEmpty()) return fail(u"unexpected positional argument"_s);
	if (parser.value(target).isEmpty() || parser.value(file).isEmpty()) return fail(u"-w and -o are required"_s);

	qs::windows::recorder::RecordingRequest request;
	const auto area = parser.value(target) == u"region" ? parseRegion(parser.value(region)) : QRect();
	if (parser.isSet(region) != area.isValid() || (parser.value(target) == u"region" && !area.isValid()))
		return fail(u"expected -w region -region WIDTHxHEIGHT+X+Y"_s);
	request.region = captureBounds(parser.value(target), area);
	request.region.setSize(QSize(request.region.width() & ~1, request.region.height() & ~1));
	if (request.region.width() < 16 || request.region.height() < 16) return fail(u"no recordable monitor or region"_s);
	bool validFps = false;
	request.fps = parser.value(fps).toInt(&validFps);
	if (!validFps || request.fps <= 0 || request.fps > 1000) return fail(u"invalid frame rate"_s);
	for (const auto& device: parser.values(audio)) {
		for (const auto& part: device.split(u'|', Qt::SkipEmptyParts)) {
			if (part == u"default_output") request.systemAudio = true;
			else if (part == u"default_input") request.microphone = true;
			else return fail(u"only default_output and default_input audio are supported"_s);
		}
	}
	const QFileInfo output(parser.value(file));
	if (output.suffix().compare(u"mp4"_s, Qt::CaseInsensitive) != 0) return fail(u"output must be an MP4 file"_s);
	request.path = output.absoluteFilePath();

	Handle stop(CreateEventW(nullptr, TRUE, FALSE, STOP_EVENT), CloseHandle);
	const auto creationError = GetLastError();
	if (!stop) return fail(u"cannot create recorder control event"_s);
	if (creationError == ERROR_ALREADY_EXISTS) return fail(u"another recording is active"_s);
	if (output.exists()) return fail(u"output file already exists"_s);
	if (!QDir().mkpath(output.absolutePath())) return fail(u"cannot create output directory"_s);

	using Controller = qs::windows::recorder::RecorderController;
	auto* recorder = Controller::instance();
	QWinEventNotifier onStop(stop.get());
	QObject::connect(&onStop, &QWinEventNotifier::activated, recorder, [&] {
		onStop.setEnabled(false);
		recorder->stop();
	});
	std::vector<Handle> signalEvents;
	std::vector<std::unique_ptr<QWinEventNotifier>> onSignals;
	for (const auto signal: {2, 15}) {
		const auto name = L"Local\\Riceport.Signal." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(signal);
		auto* event = CreateEventW(nullptr, TRUE, FALSE, name.c_str());
		if (event == nullptr) continue;
		signalEvents.emplace_back(event, CloseHandle);
		auto& notifier = onSignals.emplace_back(std::make_unique<QWinEventNotifier>(event));
		QObject::connect(notifier.get(), &QWinEventNotifier::activated, recorder, [recorder, raw = notifier.get()] {
			raw->setEnabled(false);
			recorder->stop();
		});
	}
	Handle watched(nullptr, CloseHandle);
	if (parser.isSet(stopWith)) {
		bool validPid = false;
		const auto pid = parser.value(stopWith).toULong(&validPid);
		watched.reset(validPid ? OpenProcess(SYNCHRONIZE, FALSE, pid) : nullptr);
		if (!watched) return fail(u"cannot watch process "_s + parser.value(stopWith));
	}
	std::unique_ptr<QWinEventNotifier> onOwnerExit;
	if (watched) {
		onOwnerExit = std::make_unique<QWinEventNotifier>(watched.get());
		QObject::connect(onOwnerExit.get(), &QWinEventNotifier::activated, recorder, [&] {
			onOwnerExit->setEnabled(false);
			recorder->stop();
		});
	}
	QObject::connect(recorder, &Controller::finished, &app, [&] { app.exit(0); });
	QObject::connect(recorder, &Controller::failed, &app, [&app](const QString& reason) { app.exit(fail(reason)); });
	QObject::connect(recorder, &Controller::soundUnavailable, &app, [](const QString& reason) {
		std::fprintf(stderr, "gpu-screen-recorder: system audio unavailable: %s\n", qPrintable(reason));
	});
	QObject::connect(recorder, &Controller::microphoneUnavailable, &app, [](const QString& reason, bool) {
		std::fprintf(stderr, "gpu-screen-recorder: microphone unavailable: %s\n", qPrintable(reason));
	});
	QString error;
	if (!recorder->start(request, &error)) return fail(error);
	return app.exec();
}

}

int main(int argc, char** argv) {
	if (argc == 2 && (QByteArrayView(argv[1]) == "--status" || QByteArrayView(argv[1]) == "--stop")) {
		const auto stopping = QByteArrayView(argv[1]) == "--stop";
		Handle event(OpenEventW(stopping ? EVENT_MODIFY_STATE : SYNCHRONIZE, FALSE, STOP_EVENT), CloseHandle);
		if (!event) return 1;
		return !stopping || SetEvent(event.get()) ? 0 : 1;
	}
	qunsetenv("QT_QPA_PLATFORMTHEME");
	QGuiApplication app(argc, argv);
	return run(app);
}
