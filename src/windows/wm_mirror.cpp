#include "wm_mirror.hpp"

#include <qcborarray.h>
#include <qcbormap.h>
#include <qcborvalue.h>
#include <qguiapplication.h>
#include <qobject.h>
#include <qproperty.h>
#include <qrect.h>
#include <qscreen.h>
#include <qstring.h>

#include "state_link.hpp"

namespace qs::windows {

namespace {

QRect rectFrom(const QCborValue& value) {
	auto array = value.toArray();
	if (array.size() != 4) return {};
	return {
	    static_cast<int>(array.at(0).toInteger()),
	    static_cast<int>(array.at(1).toInteger()),
	    static_cast<int>(array.at(2).toInteger()),
	    static_cast<int>(array.at(3).toInteger()),
	};
}

QScreen* screenNamed(const QString& name) {
	if (name.isEmpty()) return nullptr;
	for (auto* screen: QGuiApplication::screens()) {
		if (screen->name() == name) return screen;
	}
	return nullptr;
}

HWND hwndFrom(const QCborValue& value) {
	return reinterpret_cast<HWND>(static_cast<quintptr>(value.toInteger())); // NOLINT
}

} // namespace

MirrorWindow::MirrorWindow(WmMirror* mirror, HWND hwnd): QObject(mirror), mirror(mirror), mHwnd(hwnd) {}

quint64 MirrorWindow::address() const {
	return static_cast<quint64>(reinterpret_cast<quintptr>(this->mHwnd));
}

QString MirrorWindow::addressHex() const { return QString::number(this->address(), 16); }

MirrorWindow* MirrorWindow::owner() const {
	auto* owner = GetWindow(this->mHwnd, GW_OWNER);
	return owner == nullptr ? nullptr : this->mirror->windowFor(owner);
}

void MirrorWindow::apply(const QCborMap& fields) {
	auto has = [&fields](const char* key) { return fields.contains(QString::fromLatin1(key)); };
	auto get = [&fields](const char* key) { return fields.value(QString::fromLatin1(key)); };

	if (has("tiled")) this->mTiled = static_cast<qint32>(get("tiled").toInteger());
	if (has("ov")) this->mOverview = rectFrom(get("ov"));
	if (has("special")) this->mSpecial = get("special").toBool();

	if (has("title")) this->bTitle = get("title").toString();
	if (has("app")) this->bAppId = get("app").toString();
	if (has("exe")) this->bExePath = get("exe").toString();
	if (has("pid")) this->bPid = static_cast<quint32>(get("pid").toInteger());
	if (has("screen")) this->bScreen = screenNamed(get("screen").toString());
	if (has("rect")) this->bRect = rectFrom(get("rect"));
	if (has("min")) this->bMinimized = get("min").toBool();
	if (has("max")) this->bMaximized = get("max").toBool();
	if (has("fs")) this->bFullscreen = get("fs").toBool();
	if (has("act")) this->bActivated = get("act").toBool();
	if (has("desk")) this->bDesktop = static_cast<qint32>(get("desk").toInteger());
}

void MirrorWindow::command(const QString& op, const QCborValue& value) {
	this->mirror->send({
	    {QStringLiteral("t"), QStringLiteral("win")},
	    {QStringLiteral("w"), static_cast<qint64>(this->address())},
	    {QStringLiteral("op"), op},
	    {QStringLiteral("v"), value},
	});
}

void MirrorWindow::activate(bool followDesktop) { this->command(QStringLiteral("activate"), followDesktop); }
void MirrorWindow::close() { this->command(QStringLiteral("close")); }
void MirrorWindow::setMinimized(bool minimized) { this->command(QStringLiteral("minimize"), minimized); }
void MirrorWindow::setMaximized(bool maximized) { this->command(QStringLiteral("maximize"), maximized); }
void MirrorWindow::setFullscreen(bool fullscreen) { this->command(QStringLiteral("fullscreen"), fullscreen); }

void MirrorWindow::fullscreenOn(QScreen* screen) {
	this->command(QStringLiteral("fullscreenOn"), screen == nullptr ? QString() : screen->name());
}

WmMirror* WmMirror::instance() {
	static auto* mirror = new WmMirror(); // NOLINT
	return mirror;
}

WmMirror::WmMirror() {
	StateLink::instance()->attach([this](const QCborMap& message) { this->apply(message); });
}

void WmMirror::send(const QCborMap& command) { StateLink::instance()->handle(command); }

QByteArray WmMirror::hyprQuery(const QCborMap& request) {
	return StateLink::instance()->query(request);
}

void WmMirror::workAreaChanged(bool evenWhenTilingOff) {
	this->send({{QStringLiteral("t"), QStringLiteral("workArea")}, {QStringLiteral("off"), evenWhenTilingOff}});
}

void WmMirror::setSuperDragSuspended(bool suspended) {
	this->send({{QStringLiteral("t"), QStringLiteral("superDragSuspended")}, {QStringLiteral("v"), suspended}});
}

void WmMirror::enableWorkspaceWheel() { this->send({{QStringLiteral("t"), QStringLiteral("workspaceWheel")}}); }

void WmMirror::panelAdded(const QCborMap& panel) {
	auto command = panel;
	command.insert(QStringLiteral("t"), QStringLiteral("panelAdd"));
	this->send(command);
}

void WmMirror::panelRemoved(qint64 id) {
	this->send({{QStringLiteral("t"), QStringLiteral("panelRemove")}, {QStringLiteral("id"), id}});
}

void WmMirror::panelForgotten(qint64 id) {
	this->send({{QStringLiteral("t"), QStringLiteral("panelForget")}, {QStringLiteral("id"), id}});
}

void WmMirror::stackPanel(const QCborMap& panel) {
	auto command = panel;
	command.insert(QStringLiteral("t"), QStringLiteral("panelStack"));
	this->send(command);
}

void WmMirror::watchSettings(const QString& group) {
	this->send({{QStringLiteral("t"), QStringLiteral("watchSettings")}, {QStringLiteral("g"), group}});
}

void WmMirror::configure(const QString& key, const QVariant& value) {
	this->send({
	    {QStringLiteral("t"), QStringLiteral("configure")},
	    {QStringLiteral("k"), key},
	    {QStringLiteral("v"), QCborValue::fromVariant(value)},
	});
}

void WmMirror::dispatch(const QString& request) {
	this->send({{QStringLiteral("t"), QStringLiteral("dispatch")}, {QStringLiteral("r"), request}});
}

void WmMirror::mouseHookInstalled() { this->send({{QStringLiteral("t"), QStringLiteral("shellMouseHook")}}); }

void WmMirror::relayout() { this->send({{QStringLiteral("t"), QStringLiteral("relayout")}}); }

void WmMirror::expectBarSpace(const QString& screenName, bool top, int reserved) {
	this->send({
	    {QStringLiteral("t"), QStringLiteral("expectBarSpace")},
	    {QStringLiteral("screen"), screenName},
	    {QStringLiteral("top"), top},
	    {QStringLiteral("reserved"), reserved},
	});
}

void WmMirror::setTouchpadFingers(bool four, bool three) {
	this->send({{QStringLiteral("t"), QStringLiteral("touchpad")}, {QStringLiteral("four"), four}, {QStringLiteral("three"), three}});
}

void WmMirror::simulateSwipe(double distance, int durationMs) {
	this->send({
	    {QStringLiteral("t"), QStringLiteral("simulateSwipe")},
	    {QStringLiteral("distance"), distance},
	    {QStringLiteral("ms"), durationMs},
	});
}

void WmMirror::setFullscreenAppActive(bool active) {
	this->send({{QStringLiteral("t"), QStringLiteral("fullscreenApp")}, {QStringLiteral("v"), active}});
}

MirrorWindow* WmMirror::windowAt(const QCborValue& address) const {
	return this->byHwnd.value(hwndFrom(address));
}

void WmMirror::apply(const QCborMap& message) {
	auto type = message.value(QStringLiteral("t")).toString();
	auto address = message.value(QStringLiteral("w"));

	if (type == QStringLiteral("set")) {
		if (auto* window = this->windowAt(address)) window->apply(message);
	} else if (type == QStringLiteral("add")) {
		auto* hwnd = hwndFrom(address);
		if (this->byHwnd.contains(hwnd)) return;
		auto* window = new MirrorWindow(this, hwnd);
		window->apply(message);
		this->mWindows.append(window);
		this->byHwnd.insert(hwnd, window);
		emit this->windowAdded(window);
	} else if (type == QStringLiteral("remove")) {
		auto* window = this->byHwnd.take(hwndFrom(address));
		if (window == nullptr) return;
		this->mWindows.removeOne(window);
		if (this->mActive == window) this->mActive = nullptr;
		emit this->windowRemoved(window);
		window->deleteLater();
	} else if (type == QStringLiteral("active")) {
		auto* window = this->windowAt(address);
		if (window == this->mActive) return;
		this->mActive = window;
		emit this->activeWindowChanged();
	} else if (type == QStringLiteral("flushed")) {
		emit this->flushed();
	} else if (type == QStringLiteral("moveSizeStarted")) {
		emit this->moveSizeStarted(this->windowAt(address));
	} else if (type == QStringLiteral("moveSizeEnded")) {
		emit this->moveSizeEnded(this->windowAt(address));
	} else if (type == QStringLiteral("foreground")) {
		emit this->foregroundChanged(
		    hwndFrom(message.value(QStringLiteral("h"))),
		    static_cast<quint32>(message.value(QStringLiteral("time")).toInteger())
		);
	} else if (type == QStringLiteral("shown")) {
		auto shown = static_cast<qsizetype>(message.value(QStringLiteral("i")).toInteger());
		if (shown == this->mShown) return;
		this->mShown = shown;
		emit this->shownChanged();
	} else if (type == QStringLiteral("special")) {
		this->mSpecialMonitor = reinterpret_cast<HMONITOR>( // NOLINT
		    static_cast<quintptr>(message.value(QStringLiteral("mon")).toInteger())
		);
		this->mSpecialShown = message.value(QStringLiteral("shown")).toBool();
		if (message.value(QStringLiteral("initial")).toBool()) return;
		emit this->specialShownChanged();
	} else if (type == QStringLiteral("members")) {
		emit this->specialMembershipChanged();
	} else if (type == QStringLiteral("tiling")) {
		emit this->windowTilingChanged(this->windowAt(address));
	} else if (type == QStringLiteral("layout")) {
		emit this->layoutApplied();
	} else if (type == QStringLiteral("setting")) {
		auto key = message.value(QStringLiteral("k")).toString();
		auto value = message.value(QStringLiteral("v")).toVariant();
		auto known = this->settings.contains(key);
		auto differs = !known || this->settings.value(key) != value;
		this->settings.insert(key, value);
		if (message.value(QStringLiteral("changed")).toBool() || (known && differs)) emit this->settingChanged(key);
	} else if (type == QStringLiteral("fullscreenConflict")) {
		emit this->fullscreenConflict(
		    message.value(QStringLiteral("app")).toString(),
		    message.value(QStringLiteral("title")).toString(),
		    message.value(QStringLiteral("exclusive")).toBool()
		);
	} else if (type == QStringLiteral("verticalSwiped")) {
		emit this->verticalSwiped();
	} else if (type == QStringLiteral("pinched")) {
		emit this->pinched();
	} else if (type == QStringLiteral("panelLayer")) {
		emit this->panelLayerRequested(message.value(QStringLiteral("id")).toInteger());
	}
}

} // namespace qs::windows
