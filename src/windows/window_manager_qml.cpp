#include "window_manager_qml.hpp"

#include <qcolor.h>
#include <qlist.h>
#include <qstring.h>
#include <qstringlist.h>
#include <qvariant.h>

#include "wm_mirror.hpp"

namespace qs::windows {

WindowManager::WindowManager(QObject* parent): QObject(parent) {
	auto* mirror = WmMirror::instance();
	mirror->watchSettings(QStringLiteral("wm"));
	QObject::connect(mirror, &WmMirror::settingChanged, this, [this](const QString& key) {
		if (key == QStringLiteral("wm.borders")) emit this->bordersChanged();
		else if (key == QStringLiteral("wm.activeBorderColor")) emit this->activeBorderColorChanged();
		else if (key == QStringLiteral("wm.inactiveBorderColor")) emit this->inactiveBorderColorChanged();
		else if (key == QStringLiteral("wm.corners")) emit this->cornersChanged();
		else if (key == QStringLiteral("wm.cornerRadius")) emit this->cornerRadiusChanged();
		else if (key == QStringLiteral("wm.activeOpacity")) emit this->activeOpacityChanged();
		else if (key == QStringLiteral("wm.inactiveOpacity")) emit this->inactiveOpacityChanged();
		else if (key == QStringLiteral("wm.workspaceBackAndForth")) emit this->workspaceBackAndForthChanged();
		else if (key == QStringLiteral("wm.warpOnChangeWorkspace")) emit this->warpOnChangeWorkspaceChanged();
		else if (key == QStringLiteral("wm.hideDesktopPopup")) emit this->hideDesktopPopupChanged();
		else if (key == QStringLiteral("wm.removeEmptyDesktops")) emit this->removeEmptyDesktopsChanged();
		else if (key == QStringLiteral("wm.windowRules")) emit this->windowRulesChanged();
		else if (key == QStringLiteral("wm.dimInactive")) emit this->dimInactiveChanged();
	});
}

bool WindowManager::decorationsSupported() {
	auto* mirror = WmMirror::instance();
	mirror->watchSettings(QStringLiteral("support"));
	return mirror->setting(QStringLiteral("support.decorations")).toBool();
}

QString WindowManager::borders() const { return WmMirror::instance()->setting(QStringLiteral("wm.borders")).toString(); }
void WindowManager::setBorders(const QString& borders) { WmMirror::instance()->configure(QStringLiteral("wm.borders"), borders); }
QColor WindowManager::activeBorderColor() const { return QColor(WmMirror::instance()->setting(QStringLiteral("wm.activeBorderColor")).toString()); }
void WindowManager::setActiveBorderColor(const QColor& color) { WmMirror::instance()->configure(QStringLiteral("wm.activeBorderColor"), color.name(QColor::HexArgb)); }
QColor WindowManager::inactiveBorderColor() const { return QColor(WmMirror::instance()->setting(QStringLiteral("wm.inactiveBorderColor")).toString()); }
void WindowManager::setInactiveBorderColor(const QColor& color) { WmMirror::instance()->configure(QStringLiteral("wm.inactiveBorderColor"), color.name(QColor::HexArgb)); }
QString WindowManager::corners() const { return WmMirror::instance()->setting(QStringLiteral("wm.corners")).toString(); }
void WindowManager::setCorners(const QString& corners) { WmMirror::instance()->configure(QStringLiteral("wm.corners"), corners); }
int WindowManager::cornerRadius() const { return WmMirror::instance()->setting(QStringLiteral("wm.cornerRadius")).toInt(); }
void WindowManager::setCornerRadius(int radius) { WmMirror::instance()->configure(QStringLiteral("wm.cornerRadius"), radius); }
qreal WindowManager::activeOpacity() const { return WmMirror::instance()->setting(QStringLiteral("wm.activeOpacity")).toDouble(); }
void WindowManager::setActiveOpacity(qreal opacity) { WmMirror::instance()->configure(QStringLiteral("wm.activeOpacity"), opacity); }
qreal WindowManager::inactiveOpacity() const { return WmMirror::instance()->setting(QStringLiteral("wm.inactiveOpacity")).toDouble(); }
void WindowManager::setInactiveOpacity(qreal opacity) { WmMirror::instance()->configure(QStringLiteral("wm.inactiveOpacity"), opacity); }
bool WindowManager::workspaceBackAndForth() const { return WmMirror::instance()->setting(QStringLiteral("wm.workspaceBackAndForth")).toBool(); }
void WindowManager::setWorkspaceBackAndForth(bool enabled) { WmMirror::instance()->configure(QStringLiteral("wm.workspaceBackAndForth"), enabled); }
qint32 WindowManager::warpOnChangeWorkspace() const { return WmMirror::instance()->setting(QStringLiteral("wm.warpOnChangeWorkspace")).toInt(); }
void WindowManager::setWarpOnChangeWorkspace(qint32 mode) { WmMirror::instance()->configure(QStringLiteral("wm.warpOnChangeWorkspace"), mode); }
bool WindowManager::hideDesktopPopup() const { return WmMirror::instance()->setting(QStringLiteral("wm.hideDesktopPopup")).toBool(); }
void WindowManager::setHideDesktopPopup(bool enabled) { WmMirror::instance()->configure(QStringLiteral("wm.hideDesktopPopup"), enabled); }
bool WindowManager::removeEmptyDesktops() const { return WmMirror::instance()->setting(QStringLiteral("wm.removeEmptyDesktops")).toBool(); }
void WindowManager::setRemoveEmptyDesktops(bool enabled) { WmMirror::instance()->configure(QStringLiteral("wm.removeEmptyDesktops"), enabled); }
bool WindowManager::windowRules() const { return WmMirror::instance()->setting(QStringLiteral("wm.windowRules")).toBool(); }
void WindowManager::setWindowRules(bool enabled) { WmMirror::instance()->configure(QStringLiteral("wm.windowRules"), enabled); }
bool WindowManager::dimInactive() const { return WmMirror::instance()->setting(QStringLiteral("wm.dimInactive")).toBool(); }
void WindowManager::setDimInactive(bool enabled) { WmMirror::instance()->configure(QStringLiteral("wm.dimInactive"), enabled); }

} // namespace qs::windows
