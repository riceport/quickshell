#include <cstdio>
#include <memory>
#include <vector>

#include <qapplication.h>
#include <qcommandlineparser.h>
#include <qevent.h>
#include <qpainter.h>
#include <qscreen.h>
#include <qwidget.h>
#include <qwindow.h>

#include "../runtime/output_names.hpp"

using namespace Qt::StringLiterals;

namespace {

struct Selection {
	QPoint origin;
	QRect rect;
	bool dragging = false;
	QList<QWidget*> overlays;
};

class Overlay final: public QWidget {
public:
	Overlay(QScreen* screen, Selection& selection)
	    : QWidget(nullptr, Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool)
	    , selection(selection) {
		this->setAttribute(Qt::WA_TranslucentBackground);
		this->setCursor(Qt::CrossCursor);
		this->setFocusPolicy(Qt::StrongFocus);
		this->winId();
		this->windowHandle()->setScreen(screen);
		this->setGeometry(screen->geometry());
	}

protected:
	void paintEvent(QPaintEvent*) override {
		QPainter painter(this);
		painter.setCompositionMode(QPainter::CompositionMode_Source);
		painter.fillRect(this->rect(), QColor(0, 0, 0, 136));
		if (this->selection.rect.isEmpty()) return;

		const auto localSelection = this->selection.rect.translated(-this->geometry().topLeft());
		painter.fillRect(localSelection, QColor(0, 0, 0, 1));
		painter.setPen(QPen(Qt::black, 2));
		painter.drawRect(localSelection);
	}

	void mousePressEvent(QMouseEvent* event) override {
		if (event->button() == Qt::RightButton) return QCoreApplication::exit(1);
		if (event->button() != Qt::LeftButton || this->selection.dragging) return;
		this->selection.origin = event->globalPosition().toPoint();
		this->selection.dragging = true;
	}

	void mouseMoveEvent(QMouseEvent* event) override {
		if (!this->selection.dragging) return;
		this->setEndpoint(event->globalPosition().toPoint());
		for (auto* overlay: this->selection.overlays) overlay->update();
	}

	void mouseReleaseEvent(QMouseEvent* event) override {
		if (!this->selection.dragging || event->button() != Qt::LeftButton) return;
		this->setEndpoint(event->globalPosition().toPoint());
		QCoreApplication::exit(this->selection.rect.isEmpty() ? 1 : 0);
	}

	void keyPressEvent(QKeyEvent* event) override {
		if (event->key() == Qt::Key_Escape) QCoreApplication::exit(1);
		else QWidget::keyPressEvent(event);
	}

	void closeEvent(QCloseEvent* event) override {
		QCoreApplication::exit(1);
		QWidget::closeEvent(event);
	}

private:
	void setEndpoint(const QPoint& end) {
		const auto topLeft = QPoint(qMin(this->selection.origin.x(), end.x()), qMin(this->selection.origin.y(), end.y()));
		const auto bottomRight = QPoint(qMax(this->selection.origin.x(), end.x()), qMax(this->selection.origin.y(), end.y()));
		const auto size = bottomRight - topLeft;
		this->selection.rect = {topLeft, QSize(size.x(), size.y())};
	}

	Selection& selection;
};

QString formatSelection(QStringView format, const QRect& rect) {
	const auto* screen = QGuiApplication::screenAt(rect.topLeft());
	const auto cropped = screen ? rect.intersected(screen->geometry()) : rect;
	const auto relative = screen ? rect.topLeft() - screen->geometry().topLeft() : rect.topLeft();
	QString result;
	for (qsizetype i = 0; i < format.size(); ++i) {
		if (format[i] != u'%' || i + 1 == format.size()) {
			result += format[i];
			continue;
		}
		switch (format[++i].unicode()) {
		case u'x': result += QString::number(rect.x()); break;
		case u'y': result += QString::number(rect.y()); break;
		case u'w': result += QString::number(rect.width()); break;
		case u'h': result += QString::number(rect.height()); break;
		case u'X': result += QString::number(relative.x()); break;
		case u'Y': result += QString::number(relative.y()); break;
		case u'W': result += QString::number(cropped.width()); break;
		case u'H': result += QString::number(cropped.height()); break;
		case u'o': result += screen ? riceport::outputs::name(screen) : u"<unknown>"_s; break;
		case u'l': break;
		case u'%': result += u'%'; break;
		default: result += u'%'; result += format[i]; break;
		}
	}
	return result;
}

}

int main(int argc, char** argv) {
	qunsetenv("QT_QPA_PLATFORMTHEME");
	QApplication app(argc, argv);
	QCommandLineParser parser;
	parser.setApplicationDescription(u"Select a screen region."_s);
	parser.addHelpOption();
	const QCommandLineOption format(u"f"_s, u"Selection output format."_s, u"format"_s, u"%x,%y %wx%h\n"_s);
	parser.addOption(format);
	parser.process(app);
	if (!parser.positionalArguments().isEmpty()) return 1;

	Selection selection;
	std::vector<std::unique_ptr<Overlay>> overlays;
	Overlay* activeOverlay = nullptr;
	const auto* activeScreen = QGuiApplication::screenAt(QCursor::pos());
	for (auto* screen: QGuiApplication::screens()) {
		auto overlay = std::make_unique<Overlay>(screen, selection);
		if (screen == activeScreen) activeOverlay = overlay.get();
		selection.overlays.append(overlay.get());
		overlays.push_back(std::move(overlay));
	}
	if (overlays.empty()) return 1;
	for (const auto& overlay: overlays) overlay->show();
	if (!activeOverlay) activeOverlay = overlays.front().get();
	activeOverlay->activateWindow();
	activeOverlay->setFocus();
	QObject::connect(&app, &QGuiApplication::screenRemoved, &app, [] { QCoreApplication::exit(1); });
	const auto result = app.exec();
	if (result == 0) {
		const auto output = formatSelection(parser.value(format), selection.rect).toUtf8();
		if (std::fwrite(output.constData(), 1, output.size(), stdout) != std::size_t(output.size())) return 1;
	}
	return result;
}
