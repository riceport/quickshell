#include "window_manager_qml.hpp"

#include "window_manager.hpp"
#include "desktop_slide.hpp"
#include "desktop_trimmer.hpp"
#include "scratchpad.hpp"
#include "tiling.hpp"
#include "util.hpp"
#include "virtual_desktops.hpp"
#include "window_decorations.hpp"
#include "inactive_dim.hpp"
#include "window_rules.hpp"
#include "window_tracker.hpp"

namespace qs::windows {

WindowManager::WindowManager(QObject* parent): QObject(parent) {
	auto* decorations = DecorationManager::instance();
	auto* behavior = WorkspaceBehavior::instance();

	// clang-format off
	QObject::connect(decorations, &DecorationManager::bordersChanged, this, &WindowManager::bordersChanged);
	QObject::connect(decorations, &DecorationManager::activeColorChanged, this, &WindowManager::activeBorderColorChanged);
	QObject::connect(decorations, &DecorationManager::inactiveColorChanged, this, &WindowManager::inactiveBorderColorChanged);
	QObject::connect(decorations, &DecorationManager::cornersChanged, this, &WindowManager::cornersChanged);
	QObject::connect(decorations, &DecorationManager::cornerRadiusChanged, this, &WindowManager::cornerRadiusChanged);
	QObject::connect(decorations, &DecorationManager::activeOpacityChanged, this, &WindowManager::activeOpacityChanged);
	QObject::connect(decorations, &DecorationManager::inactiveOpacityChanged, this, &WindowManager::inactiveOpacityChanged);
	QObject::connect(behavior, &WorkspaceBehavior::backAndForthChanged, this, &WindowManager::workspaceBackAndForthChanged);
	QObject::connect(behavior, &WorkspaceBehavior::warpOnChangeChanged, this, &WindowManager::warpOnChangeWorkspaceChanged);
	QObject::connect(behavior, &WorkspaceBehavior::hideSwitchPopupChanged, this, &WindowManager::hideDesktopPopupChanged);
	QObject::connect(DesktopTrimmer::instance(), &DesktopTrimmer::enabledChanged, this, &WindowManager::removeEmptyDesktopsChanged);
	QObject::connect(WindowRules::instance(), &WindowRules::enabledChanged, this, &WindowManager::windowRulesChanged);
	QObject::connect(InactiveDim::instance(), &InactiveDim::enabledChanged, this, &WindowManager::dimInactiveChanged);
	// clang-format on
}

bool WindowManager::decorationsSupported() { return DecorationManager::supported(); }

QString WindowManager::borders() const { return DecorationManager::instance()->borders(); }
void WindowManager::setBorders(const QString& borders) {
	DecorationManager::instance()->setBorders(borders);
}

QColor WindowManager::activeBorderColor() const { return DecorationManager::instance()->activeColor(); }
void WindowManager::setActiveBorderColor(const QColor& color) {
	DecorationManager::instance()->setActiveColor(color);
}

QColor WindowManager::inactiveBorderColor() const {
	return DecorationManager::instance()->inactiveColor();
}
void WindowManager::setInactiveBorderColor(const QColor& color) {
	DecorationManager::instance()->setInactiveColor(color);
}

QString WindowManager::corners() const { return DecorationManager::instance()->corners(); }
int WindowManager::cornerRadius() const { return DecorationManager::instance()->cornerRadius(); }
void WindowManager::setCornerRadius(int radius) { DecorationManager::instance()->setCornerRadius(radius); }
void WindowManager::setCorners(const QString& corners) {
	DecorationManager::instance()->setCorners(corners);
}

qreal WindowManager::activeOpacity() const { return DecorationManager::instance()->activeOpacity(); }
void WindowManager::setActiveOpacity(qreal opacity) {
	DecorationManager::instance()->setActiveOpacity(opacity);
}

qreal WindowManager::inactiveOpacity() const {
	return DecorationManager::instance()->inactiveOpacity();
}
void WindowManager::setInactiveOpacity(qreal opacity) {
	DecorationManager::instance()->setInactiveOpacity(opacity);
}

bool WindowManager::workspaceBackAndForth() const {
	return WorkspaceBehavior::instance()->backAndForth();
}
void WindowManager::setWorkspaceBackAndForth(bool enabled) {
	WorkspaceBehavior::instance()->setBackAndForth(enabled);
}

qint32 WindowManager::warpOnChangeWorkspace() const {
	return WorkspaceBehavior::instance()->warpOnChange();
}
void WindowManager::setWarpOnChangeWorkspace(qint32 mode) {
	WorkspaceBehavior::instance()->setWarpOnChange(mode);
}

bool WindowManager::hideDesktopPopup() const {
	return WorkspaceBehavior::instance()->hideSwitchPopup();
}
void WindowManager::setHideDesktopPopup(bool enabled) {
	WorkspaceBehavior::instance()->setHideSwitchPopup(enabled);
}

bool WindowManager::removeEmptyDesktops() const { return DesktopTrimmer::instance()->enabled(); }

void WindowManager::setRemoveEmptyDesktops(bool enabled) {
	DesktopTrimmer::instance()->setEnabled(enabled);
}

bool WindowManager::windowRules() const { return WindowRules::instance()->enabled(); }
void WindowManager::setWindowRules(bool enabled) { WindowRules::instance()->setEnabled(enabled); }
bool WindowManager::dimInactive() const { return InactiveDim::instance()->enabled(); }
void WindowManager::setDimInactive(bool enabled) { InactiveDim::instance()->setEnabled(enabled); }

} // namespace qs::windows
