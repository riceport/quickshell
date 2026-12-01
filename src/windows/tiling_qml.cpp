#include "tiling_qml.hpp"

#include "tiling.hpp"
#include "elevated_helper/client.hpp"
#include "dwindle_scene.hpp"
#include "focus_on_activate.hpp"
#include "shell_bridge.hpp"
#include "scratchpad.hpp"
#include "super_drag.hpp"
#include "tiling_target.hpp"
#include "startup.hpp"
#include "util.hpp"
#include "virtual_desktops.hpp"
#include "window_decorations.hpp"
#include "window_motion.hpp"
#include "window_tracker.hpp"

namespace qs::windows {

Tiling::Tiling(QObject* parent): QObject(parent) {
	auto* manager = TilingManager::instance();
	QObject::connect(manager, &TilingManager::enabledChanged, this, &Tiling::enabledChanged);
	QObject::connect(manager, &TilingManager::suppressWindowShadowsChanged, this, &Tiling::suppressWindowShadowsChanged);
	QObject::connect(manager, &TilingManager::animateMovesChanged, this, &Tiling::animateMovesChanged);
	QObject::connect(manager, &TilingManager::gapsInChanged, this, &Tiling::gapsInChanged);
	QObject::connect(manager, &TilingManager::gapsOutChanged, this, &Tiling::gapsOutChanged);
	// clang-format off
	QObject::connect(manager, &TilingManager::preserveSplitChanged, this, &Tiling::preserveSplitChanged);
	// clang-format on
	QObject::connect(manager, &TilingManager::excludedChanged, this, &Tiling::excludedChanged);
	QObject::connect(manager, &TilingManager::fullscreenScreensChanged, this, &Tiling::fullscreenScreensChanged);
	QObject::connect(manager, &TilingManager::fullscreenConflict, this, &Tiling::fullscreenConflict);
	QObject::connect(manager, &TilingManager::layoutChanged, this, &Tiling::layoutChanged);
	QObject::connect(manager, &TilingManager::smartSplitChanged, this, &Tiling::smartSplitChanged);
	QObject::connect(manager, &TilingManager::forceSplitChanged, this, &Tiling::forceSplitChanged);
	// clang-format off
	QObject::connect(manager, &TilingManager::defaultSplitRatioChanged, this, &Tiling::defaultSplitRatioChanged);
	QObject::connect(manager, &TilingManager::masterNewStatusChanged, this, &Tiling::masterNewStatusChanged);
	QObject::connect(manager, &TilingManager::masterNewOnTopChanged, this, &Tiling::masterNewOnTopChanged);
	QObject::connect(manager, &TilingManager::masterOrientationChanged, this, &Tiling::masterOrientationChanged);
	// clang-format on
	QObject::connect(manager, &TilingManager::masterFactorChanged, this, &Tiling::masterFactorChanged);
	// clang-format off
	QObject::connect(manager, &TilingManager::scrollingColumnWidthChanged, this, &Tiling::scrollingColumnWidthChanged);
	QObject::connect(manager, &TilingManager::scrollingPresetsChanged, this, &Tiling::scrollingPresetsChanged);
	QObject::connect(manager, &TilingManager::scrollingCenterChanged, this, &Tiling::scrollingCenterChanged);
	// clang-format on
}

void Tiling::relayout() { TilingManager::instance()->relayout(); }
void Tiling::expectBarSpace(const QString& screenName, bool top, int reserved) {
	TilingManager::instance()->expectBarSpace(screenName, top, reserved);
}

bool Tiling::enabled() const { return TilingManager::instance()->enabled(); }
void Tiling::setEnabled(bool enabled) { TilingManager::instance()->setEnabled(enabled); }
bool Tiling::suppressWindowShadows() const { return TilingManager::instance()->suppressWindowShadows(); }
bool Tiling::animateMoves() const { return TilingManager::instance()->animateMoves(); }
void Tiling::setAnimateMoves(bool animate) { TilingManager::instance()->setAnimateMoves(animate); }
bool Tiling::environmentChanging() const { return TilingManager::instance()->environmentChanging(); }
void Tiling::setEnvironmentChanging(bool changing) { TilingManager::instance()->setEnvironmentChanging(changing); }
void Tiling::setSuppressWindowShadows(bool suppress) { TilingManager::instance()->setSuppressWindowShadows(suppress); }
qint32 Tiling::gapsIn() const { return TilingManager::instance()->gapsIn(); }
void Tiling::setGapsIn(qint32 gaps) { TilingManager::instance()->setGapsIn(gaps); }
qint32 Tiling::gapsOut() const { return TilingManager::instance()->gapsOut(); }
void Tiling::setGapsOut(qint32 gaps) { TilingManager::instance()->setGapsOut(gaps); }
bool Tiling::preserveSplit() const { return TilingManager::instance()->preserveSplit(); }
void Tiling::setPreserveSplit(bool preserve) {
	TilingManager::instance()->setPreserveSplit(preserve);
}
QStringList Tiling::excluded() const { return TilingManager::instance()->excluded(); }
QStringList Tiling::fullscreenScreens() const { return TilingManager::instance()->fullscreenScreens(); }
void Tiling::setExcluded(const QStringList& excluded) {
	TilingManager::instance()->setExcluded(excluded);
}

QString Tiling::layout() const { return TilingManager::instance()->layout(); }
void Tiling::setLayout(const QString& layout) { TilingManager::instance()->setLayout(layout); }
bool Tiling::smartSplit() const { return TilingManager::instance()->smartSplit(); }
void Tiling::setSmartSplit(bool smart) { TilingManager::instance()->setSmartSplit(smart); }
qint32 Tiling::forceSplit() const { return TilingManager::instance()->forceSplit(); }
void Tiling::setForceSplit(qint32 force) { TilingManager::instance()->setForceSplit(force); }
double Tiling::defaultSplitRatio() const { return TilingManager::instance()->defaultSplitRatio(); }
void Tiling::setDefaultSplitRatio(double ratio) {
	TilingManager::instance()->setDefaultSplitRatio(ratio);
}
QString Tiling::masterNewStatus() const { return TilingManager::instance()->masterNewStatus(); }
void Tiling::setMasterNewStatus(const QString& status) {
	TilingManager::instance()->setMasterNewStatus(status);
}
bool Tiling::masterNewOnTop() const { return TilingManager::instance()->masterNewOnTop(); }
void Tiling::setMasterNewOnTop(bool onTop) { TilingManager::instance()->setMasterNewOnTop(onTop); }
QString Tiling::masterOrientation() const { return TilingManager::instance()->masterOrientation(); }
void Tiling::setMasterOrientation(const QString& orientation) {
	TilingManager::instance()->setMasterOrientation(orientation);
}
double Tiling::masterFactor() const { return TilingManager::instance()->masterFactor(); }
void Tiling::setMasterFactor(double factor) { TilingManager::instance()->setMasterFactor(factor); }
double Tiling::scrollingColumnWidth() const {
	return TilingManager::instance()->scrollingColumnWidth();
}
void Tiling::setScrollingColumnWidth(double width) {
	TilingManager::instance()->setScrollingColumnWidth(width);
}
QList<double> Tiling::scrollingPresets() const {
	return TilingManager::instance()->scrollingPresets();
}
void Tiling::setScrollingPresets(const QList<double>& presets) {
	TilingManager::instance()->setScrollingPresets(presets);
}
QString Tiling::scrollingCenter() const { return TilingManager::instance()->scrollingCenter(); }
void Tiling::setScrollingCenter(const QString& center) {
	TilingManager::instance()->setScrollingCenter(center);
}

} // namespace qs::windows
