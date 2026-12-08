#include <algorithm>
#include <cstdio>
#include <fcntl.h>
#include <io.h>
#include <limits>

#include <qcommandlineparser.h>
#include <qdatetime.h>
#include <qdir.h>
#include <qfile.h>
#include <qguiapplication.h>
#include <qimagewriter.h>
#include <qmath.h>
#include <qpainter.h>
#include <qregularexpression.h>
#include <qsavefile.h>
#include <qscreen.h>
#include <qstandardpaths.h>
#include <qtimer.h>

#include "../capture.hpp"
#include "util.hpp"
#include "../runtime/output_names.hpp"

using namespace Qt::StringLiterals;

namespace {

int fail(const QString& message) {
	std::fprintf(stderr, "grim: %s\n", qPrintable(message));
	return 1;
}

QRect parseRegion(const QString& text) {
	static const QRegularExpression pattern(uR"(^(-?\d+),(-?\d+)\s+(\d+)x(\d+)$)"_s);
	const auto match = pattern.match(text.trimmed());
	if (!match.hasMatch()) return {};

	int values[4];
	for (int i = 0; i < 4; ++i) {
		bool ok = false;
		values[i] = match.captured(i + 1).toInt(&ok);
		if (!ok || values[i] == std::numeric_limits<int>::min()) return {};
	}
	const auto [x, y, width, height] = values;
	if (width <= 0 || height <= 0 || qint64(x) + width > std::numeric_limits<int>::max()
	    || qint64(y) + height > std::numeric_limits<int>::max()) return {};
	return {x, y, width, height};
}

int run() {
	QCommandLineParser parser;
	parser.setApplicationDescription(u"Capture a screen or region as PNG."_s);
	parser.addHelpOption();
	const QCommandLineOption output(u"o"_s, u"Capture the named output."_s, u"output"_s);
	const QCommandLineOption geometry(u"g"_s, u"Capture x,y WIDTHxHEIGHT in logical screen coordinates."_s, u"geometry"_s);
	const QCommandLineOption compression(u"l"_s, u"PNG compression from 0 to 9."_s, u"level"_s, u"6"_s);
	parser.addOptions({output, geometry, compression});
	parser.addPositionalArgument(u"file"_s, u"Output path. Use - for standard output."_s, u"[file|-]"_s);
	parser.process(QCoreApplication::arguments());
	const auto files = parser.positionalArguments();
	if (files.size() > 1) return fail(u"expected at most one output path"_s);

	bool validLevel = false;
	const auto level = parser.value(compression).toInt(&validLevel);
	if (!validLevel || level < 0 || level > 9) return fail(u"PNG compression must be between 0 and 9"_s);
	const auto pngCompression = qRound(level * 100.0 / 9);

	QRect region;
	if (parser.isSet(geometry)) {
		region = parseRegion(parser.value(geometry));
		if (!region.isValid()) return fail(u"invalid region; expected x,y WIDTHxHEIGHT"_s);
	}

	const auto outputName = parser.value(output);
	QList<QScreen*> screens;
	QRect bounds;
	qreal scale = 1;
	for (auto* screen: QGuiApplication::screens()) {
		if (parser.isSet(output) && riceport::outputs::screenNamed(outputName) != screen) continue;
		const auto area = screen->geometry();
		if (region.isValid() && !region.intersects(area)) continue;
		screens.append(screen);
		bounds = bounds.united(area);
		scale = std::max(scale, screen->devicePixelRatio());
	}
	if (screens.isEmpty()) return fail(u"no output matches the capture selection"_s);
	if (region.isValid()) bounds = region;
	if (bounds.width() * scale > std::numeric_limits<int>::max()
	    || bounds.height() * scale > std::numeric_limits<int>::max()) return fail(u"capture dimensions are too large"_s);

	QImage result(bounds.size() * scale, QImage::Format_RGB32);
	if (result.isNull()) return fail(u"could not allocate the capture image"_s);
	result.fill(Qt::black);
	QPainter painter(&result);
	painter.setRenderHint(QPainter::SmoothPixmapTransform);
	painter.scale(scale, scale);
	painter.translate(-qreal(bounds.x()), -qreal(bounds.y()));
	for (auto* screen: screens) {
		const auto monitor = qs::windows::monitorForScreen(screen);
		if (!monitor) return fail(u"could not resolve monitor %1"_s.arg(screen->name()));
		const auto image = qs::windows::capture::CaptureThread::instance()->grabMonitor(monitor);
		if (image.isNull()) return fail(u"could not capture %1"_s.arg(screen->name()));
		painter.drawImage(screen->geometry(), image);
	}
	painter.end();

	if (files.value(0) == u"-") {
		QFile stream;
		if (_setmode(_fileno(stdout), _O_BINARY) == -1 || !stream.open(stdout, QIODevice::WriteOnly))
			return fail(u"could not open standard output"_s);
		QImageWriter writer(&stream, "png");
		writer.setCompression(pngCompression);
		if (!writer.write(result)) return fail(writer.errorString());
		if (!stream.flush()) return fail(stream.errorString());
		return 0;
	}

	const auto path = files.isEmpty() ? QDir(QStandardPaths::writableLocation(QStandardPaths::PicturesLocation))
	                                       .filePath(QString::number(QDateTime::currentSecsSinceEpoch()) + u"_grim.png"_s)
	                                 : files.first();
	QSaveFile file(path);
	if (!file.open(QIODevice::WriteOnly)) return fail(file.errorString());
	QImageWriter writer(&file, "png");
	writer.setCompression(pngCompression);
	if (!writer.write(result)) return fail(writer.errorString());
	if (!file.commit()) return fail(file.errorString());
	return 0;
}

}

int main(int argc, char** argv) {
	qunsetenv("QT_QPA_PLATFORMTHEME");
	QGuiApplication app(argc, argv);
	QTimer::singleShot(0, &app, [&app] { app.exit(run()); });
	return app.exec();
}
