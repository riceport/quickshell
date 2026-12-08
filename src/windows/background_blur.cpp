#include "background_blur.hpp"
#include <algorithm>

#include <dwmapi.h>
#include <qbytearray.h>
#include <qlogging.h>
#include <qloggingcategory.h>
#include <qqmlcomponent.h>
#include <qqmlcontext.h>
#include <qqmlengine.h>
#include <qquickwindow.h>
#include <qrect.h>
#include <qsize.h>
#include <qstring.h>
#include <qt_windows.h>
#include <qtimer.h>
#include <qurl.h>
#include <qvariant.h>

#include "panel_window.hpp"
#include "wm_mirror.hpp"

namespace qs::windows {

namespace {

Q_LOGGING_CATEGORY(logBackgroundBlur, "quickshell.windows.blur.background", QtWarningMsg);

constexpr int MAX_PASSES = 8;
constexpr qint64 LIVE_AFTER_MOVE_MS = 400;

QByteArray shaderUrl(const char* name) {
	return QByteArray("\"qrc:/Quickshell/Windows/shaders/") + name + ".frag.qsb\"";
}

QByteArray layerQml(int passes) {
	QByteArray qml = R"(
import QtQuick

Item {
	id: root
	anchors.fill: parent
	z: 1
	property Item sourceItem: null
	property real dpr: 1
	property real blurSize: 8
	property real contrast: 0.8916
	property real brightness: 1
	property real noise: 0.0117
	property real vibrancy: 0.1696
	property real vibrancyDarkness: 0
	property real cornerRadius: 0
	property var patches: []
	visible: patches.length > 0
	readonly property real pixelWidth: Math.max(1, width * dpr)
	readonly property real pixelHeight: Math.max(1, height * dpr)
	readonly property vector2d downHalf: Qt.vector2d(0.5 / (pixelWidth / 2), 0.5 / (pixelHeight / 2))
	readonly property vector2d upHalf: Qt.vector2d(0.5 / (pixelWidth * 2), 0.5 / (pixelHeight * 2))

	ShaderEffectSource {
		id: layer_in
		sourceItem: root.sourceItem
		hideSource: false
		visible: false
		width: root.width
		height: root.height
	}

	ShaderEffect {
		id: step0
		width: root.width
		height: root.height
		property var source: layer_in
		property real contrast: root.contrast
		property real brightness: root.brightness
		fragmentShader: )";
	qml += shaderUrl("blur_prepare");
	qml += R"(
	}

	ShaderEffectSource { id: layer0; sourceItem: step0; hideSource: true; visible: false }
)";

	auto previous = 0;
	auto next = 1;
	for (auto i = 0; i < passes * 2; i++) {
		const auto down = i < passes;
		const auto id = QByteArray::number(next);
		const auto from = QByteArray::number(previous);
		qml += "\n\tShaderEffect {\n\t\tid: step" + id + "\n\t\twidth: root.width\n\t\theight: root.height\n";
		qml += "\t\tproperty var source: layer" + from + "\n";
		qml += "\t\tproperty real radius: root.blurSize\n";
		if (down) {
			qml += "\t\tproperty vector2d halfpixel: root.downHalf\n";
			qml += "\t\tproperty real passes: " + QByteArray::number(passes) + "\n";
			qml += "\t\tproperty real vibrancy: root.vibrancy\n";
			qml += "\t\tproperty real vibrancyDarkness: root.vibrancyDarkness\n";
			qml += "\t\tfragmentShader: " + shaderUrl("blur_down") + "\n";
		} else {
			qml += "\t\tproperty vector2d halfpixel: root.upHalf\n";
			qml += "\t\tfragmentShader: " + shaderUrl("blur_up") + "\n";
		}
		qml += "\t}\n";
		qml += "\tShaderEffectSource { id: layer" + id + "; sourceItem: step" + id + "; hideSource: true; visible: false }\n";
		previous = next;
		next++;
	}

	qml += R"(
	Repeater {
		model: root.patches.length

		ShaderEffect {
			required property int index
			readonly property rect area: index < root.patches.length ? root.patches[index] : Qt.rect(0, 0, 0, 0)
			x: area.x
			y: area.y
			width: area.width
			height: area.height
			property var source: layer)";
	qml += QByteArray::number(previous);
	qml += R"(
			property rect patchRect: area
			property size fullSize: Qt.size(root.width, root.height)
			property real cornerRadius: root.cornerRadius
			property real noise: root.noise
			property real brightness: root.brightness
			fragmentShader: )";
	qml += shaderUrl("blur_patch");
	qml += R"(
		}
	}
}
)";
	return qml;
}

bool cloaked(HWND hwnd) {
	DWORD value = 0;
	return SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &value, sizeof(value))) && value != 0;
}

QRect frameBounds(HWND hwnd) {
	RECT rect {};
	if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &rect, sizeof(rect)))
	    && !GetWindowRect(hwnd, &rect))
	{
		return {};
	}
	return {QPoint(rect.left, rect.top), QPoint(rect.right - 1, rect.bottom - 1)};
}

} // namespace

BackgroundBlur* BackgroundBlur::instance() {
	static auto* blur = new BackgroundBlur(); // NOLINT
	return blur;
}

BackgroundBlur::BackgroundBlur() {
	auto* mirror = WmMirror::instance();
	QObject::connect(mirror, &WmMirror::windowAdded, this, [this](MirrorWindow* window) {
		this->watchWindow(window);
		this->scheduleRefresh();
	});
	QObject::connect(mirror, &WmMirror::windowRemoved, this, &BackgroundBlur::scheduleRefresh);
	QObject::connect(mirror, &WmMirror::currentDesktopChanged, this, &BackgroundBlur::scheduleRefresh);
	QObject::connect(mirror, &WmMirror::shownChanged, this, &BackgroundBlur::scheduleRefresh);
	QObject::connect(mirror, &WmMirror::specialShownChanged, this, &BackgroundBlur::scheduleRefresh);
	QObject::connect(mirror, &WmMirror::specialMembershipChanged, this, &BackgroundBlur::scheduleRefresh);
	QObject::connect(mirror, &WmMirror::slidingChanged, this, &BackgroundBlur::scheduleRefresh);
	QObject::connect(mirror, &WmMirror::moveSizeStarted, this, [this] {
		this->moving++;
		this->keepLive();
	});
	QObject::connect(mirror, &WmMirror::moveSizeEnded, this, [this] {
		this->moving = std::max(0, this->moving - 1);
		this->keepLive();
	});
	QObject::connect(mirror, &WmMirror::settingChanged, this, [this](const QString& key) {
		if (key.startsWith(QStringLiteral("blur.")) || key == QStringLiteral("wm.cornerRadius")) this->scheduleRefresh();
	});
	for (auto* window: mirror->windows()) this->watchWindow(window);
	mirror->watchSettings(QStringLiteral("blur"));
	mirror->watchSettings(QStringLiteral("wm"));
}

void BackgroundBlur::watchWindow(MirrorWindow* window) {
	QObject::connect(window, &MirrorWindow::rectChanged, this, &BackgroundBlur::keepLive);
	QObject::connect(window, &MirrorWindow::minimizedChanged, this, &BackgroundBlur::scheduleRefresh);
	QObject::connect(window, &MirrorWindow::fullscreenChanged, this, &BackgroundBlur::scheduleRefresh);
	QObject::connect(window, &MirrorWindow::desktopChanged, this, &BackgroundBlur::scheduleRefresh);
	QObject::connect(window, &MirrorWindow::blurChanged, this, &BackgroundBlur::scheduleRefresh);
}

void BackgroundBlur::track(WinPanelWindow* panel) {
	if (panel == nullptr) return;
	auto found = std::ranges::find_if(this->layers, [panel](const Layer& layer) { return layer.panel == panel; });
	if (found == this->layers.end()) {
		if (panel->layer() != PanelLayer::Background) return;
		this->layers.append({.panel = panel});
		QObject::connect(panel, &QObject::destroyed, this, &BackgroundBlur::scheduleRefresh);
		if (auto* window = panel->backingWindow()) {
			QObject::connect(window, &QWindow::xChanged, this, &BackgroundBlur::scheduleRefresh);
			QObject::connect(window, &QWindow::yChanged, this, &BackgroundBlur::scheduleRefresh);
			QObject::connect(window, &QWindow::widthChanged, this, &BackgroundBlur::scheduleRefresh);
			QObject::connect(window, &QWindow::heightChanged, this, &BackgroundBlur::scheduleRefresh);
		}
	}
	this->scheduleRefresh();
}

void BackgroundBlur::scheduleRefresh() {
	if (this->pending) return;
	this->pending = true;
	QTimer::singleShot(0, this, [this] {
		this->pending = false;
		this->refresh();
	});
}

void BackgroundBlur::detach(Layer& layer) {
	delete layer.item.data();
	layer.item = nullptr;
	layer.passes = 0;
}

void BackgroundBlur::attach(Layer& layer, int passes) {
	if (layer.item != nullptr && layer.passes == passes) return;
	detach(layer);

	auto* window = layer.panel->backingWindow();
	auto* engine = qmlEngine(layer.panel);
	if (window == nullptr || engine == nullptr) return;

	QQmlComponent component(engine);
	component.setData(layerQml(passes), QUrl());
	if (!component.isReady()) {
		qCWarning(logBackgroundBlur).noquote() << "Blur layer did not load:" << component.errorString().trimmed();
		return;
	}

	auto* object = component.beginCreate(engine->rootContext());
	auto* item = qobject_cast<QQuickItem*>(object);
	if (item == nullptr) {
		delete object;
		return;
	}
	item->setParentItem(window->contentItem());
	item->setParent(window->contentItem());
	item->setProperty("sourceItem", QVariant::fromValue(layer.panel->contentItem()));
	component.completeCreate();

	layer.item = item;
	layer.passes = passes;
}

void BackgroundBlur::refresh() {
	this->layers.removeIf([](const Layer& layer) { return layer.panel == nullptr; });

	auto* mirror = WmMirror::instance();
	const auto options = mirror->setting(QStringLiteral("blur.options")).toMap();
	const auto enabled = !options.isEmpty() && options.value(QStringLiteral("enabled")).toBool();
	const auto passes = std::clamp(options.value(QStringLiteral("passes")).toInt(), 1, MAX_PASSES);
	const auto cornerRadius = mirror->setting(QStringLiteral("wm.cornerRadius")).toDouble();

	for (auto& layer: this->layers) {
		if (!enabled || layer.panel->layer() != PanelLayer::Background) {
			detach(layer);
			continue;
		}

		this->attach(layer, passes);
		auto* item = layer.item.data();
		auto* window = layer.panel->backingWindow();
		if (item == nullptr || window == nullptr) continue;

		item->setProperty("dpr", window->devicePixelRatio());
		item->setProperty("blurSize", options.value(QStringLiteral("size")).toDouble());
		item->setProperty("contrast", options.value(QStringLiteral("contrast")).toDouble());
		item->setProperty("brightness", options.value(QStringLiteral("brightness")).toDouble());
		item->setProperty("noise", options.value(QStringLiteral("noise")).toDouble());
		item->setProperty("vibrancy", options.value(QStringLiteral("vibrancy")).toDouble());
		item->setProperty("vibrancyDarkness", options.value(QStringLiteral("vibrancy_darkness")).toDouble());
		item->setProperty("cornerRadius", cornerRadius);
		this->updatePatches(layer);
		if (this->live()) {
			QObject::connect(window, &QQuickWindow::frameSwapped, this, &BackgroundBlur::onFrame, Qt::UniqueConnection);
			window->update();
		}
	}
}

bool BackgroundBlur::live() const {
	return this->moving > 0 || (this->lastMove.isValid() && this->lastMove.elapsed() < LIVE_AFTER_MOVE_MS);
}

void BackgroundBlur::keepLive() {
	this->lastMove.restart();
	this->scheduleRefresh();
}

void BackgroundBlur::onFrame() {
	if (!this->live()) return;
	for (auto& layer: this->layers) {
		auto* window = layer.panel == nullptr ? nullptr : layer.panel->backingWindow();
		if (window == nullptr || layer.item == nullptr) continue;
		this->updatePatches(layer);
		window->update();
	}
}

void BackgroundBlur::updatePatches(Layer& layer) const {
	auto* item = layer.item.data();
	auto* window = layer.panel == nullptr ? nullptr : layer.panel->backingWindow();
	if (item == nullptr || window == nullptr) return;

	auto* mirror = WmMirror::instance();
	const auto options = mirror->setting(QStringLiteral("blur.options")).toMap();
	const auto blurSpecial = options.value(QStringLiteral("special")).toBool();
	const auto area = frameBounds(reinterpret_cast<HWND>(window->winId())); // NOLINT
	const auto dpr = window->devicePixelRatio();

	QVariantList patches;
	if (!mirror->sliding() && !area.isEmpty()) {
		for (auto* mirrored: mirror->windows()) {
			if (!mirrored->blur() || mirrored->minimized() || mirrored->fullscreen()) continue;
			if (mirrored->special() && !blurSpecial) continue;
			auto desktop = mirrored->desktop();
			if (desktop >= 0 && desktop != mirror->currentDesktop()) continue;
			auto* hwnd = mirrored->hwnd();
			if (!IsWindowVisible(hwnd) || IsIconic(hwnd) || cloaked(hwnd)) continue;
			auto rect = frameBounds(hwnd).intersected(area);
			if (rect.isEmpty()) continue;
			const auto local = rect.translated(-area.topLeft());
			patches.append(QRectF(local.x() / dpr, local.y() / dpr, local.width() / dpr, local.height() / dpr));
		}
	}

	if (item->property("patches").toList() != patches) item->setProperty("patches", patches);
}

} // namespace qs::windows
