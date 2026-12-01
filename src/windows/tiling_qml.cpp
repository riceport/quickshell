#include "tiling_qml.hpp"

#include <qcolor.h>
#include <qlist.h>
#include <qstring.h>
#include <qstringlist.h>
#include <qvariant.h>

#include "wm_mirror.hpp"

namespace qs::windows {

Tiling::Tiling(QObject* parent): QObject(parent) {
	auto* mirror = WmMirror::instance();
	mirror->watchSettings(QStringLiteral("tiling"));
	QObject::connect(mirror, &WmMirror::settingChanged, this, [this](const QString& key) {
		if (key == QStringLiteral("tiling.enabled")) emit this->enabledChanged();
		else if (key == QStringLiteral("tiling.suppressWindowShadows")) emit this->suppressWindowShadowsChanged();
		else if (key == QStringLiteral("tiling.animateMoves")) emit this->animateMovesChanged();
		else if (key == QStringLiteral("tiling.gapsIn")) emit this->gapsInChanged();
		else if (key == QStringLiteral("tiling.gapsOut")) emit this->gapsOutChanged();
		else if (key == QStringLiteral("tiling.preserveSplit")) emit this->preserveSplitChanged();
		else if (key == QStringLiteral("tiling.excluded")) emit this->excludedChanged();
		else if (key == QStringLiteral("tiling.fullscreenScreens")) emit this->fullscreenScreensChanged();
		else if (key == QStringLiteral("tiling.layout")) emit this->layoutChanged();
		else if (key == QStringLiteral("tiling.smartSplit")) emit this->smartSplitChanged();
		else if (key == QStringLiteral("tiling.forceSplit")) emit this->forceSplitChanged();
		else if (key == QStringLiteral("tiling.defaultSplitRatio")) emit this->defaultSplitRatioChanged();
		else if (key == QStringLiteral("tiling.masterNewStatus")) emit this->masterNewStatusChanged();
		else if (key == QStringLiteral("tiling.masterNewOnTop")) emit this->masterNewOnTopChanged();
		else if (key == QStringLiteral("tiling.masterOrientation")) emit this->masterOrientationChanged();
		else if (key == QStringLiteral("tiling.masterFactor")) emit this->masterFactorChanged();
		else if (key == QStringLiteral("tiling.scrollingColumnWidth")) emit this->scrollingColumnWidthChanged();
		else if (key == QStringLiteral("tiling.scrollingPresets")) emit this->scrollingPresetsChanged();
		else if (key == QStringLiteral("tiling.scrollingCenter")) emit this->scrollingCenterChanged();
	});
	QObject::connect(mirror, &WmMirror::fullscreenConflict, this, &Tiling::fullscreenConflict);
}

void Tiling::relayout() { WmMirror::instance()->relayout(); }
void Tiling::expectBarSpace(const QString& screenName, bool top, int reserved) {
	WmMirror::instance()->expectBarSpace(screenName, top, reserved);
}

bool Tiling::enabled() const { return WmMirror::instance()->setting(QStringLiteral("tiling.enabled")).toBool(); }
void Tiling::setEnabled(bool enabled) { WmMirror::instance()->configure(QStringLiteral("tiling.enabled"), enabled); }
bool Tiling::suppressWindowShadows() const { return WmMirror::instance()->setting(QStringLiteral("tiling.suppressWindowShadows")).toBool(); }
void Tiling::setSuppressWindowShadows(bool suppress) { WmMirror::instance()->configure(QStringLiteral("tiling.suppressWindowShadows"), suppress); }
bool Tiling::animateMoves() const { return WmMirror::instance()->setting(QStringLiteral("tiling.animateMoves")).toBool(); }
void Tiling::setAnimateMoves(bool animate) { WmMirror::instance()->configure(QStringLiteral("tiling.animateMoves"), animate); }
bool Tiling::environmentChanging() const { return WmMirror::instance()->setting(QStringLiteral("tiling.environmentChanging")).toBool(); }
void Tiling::setEnvironmentChanging(bool changing) { WmMirror::instance()->configure(QStringLiteral("tiling.environmentChanging"), changing); }
qint32 Tiling::gapsIn() const { return WmMirror::instance()->setting(QStringLiteral("tiling.gapsIn")).toInt(); }
void Tiling::setGapsIn(qint32 gaps) { WmMirror::instance()->configure(QStringLiteral("tiling.gapsIn"), gaps); }
qint32 Tiling::gapsOut() const { return WmMirror::instance()->setting(QStringLiteral("tiling.gapsOut")).toInt(); }
void Tiling::setGapsOut(qint32 gaps) { WmMirror::instance()->configure(QStringLiteral("tiling.gapsOut"), gaps); }
bool Tiling::preserveSplit() const { return WmMirror::instance()->setting(QStringLiteral("tiling.preserveSplit")).toBool(); }
void Tiling::setPreserveSplit(bool preserve) { WmMirror::instance()->configure(QStringLiteral("tiling.preserveSplit"), preserve); }
QStringList Tiling::excluded() const { return WmMirror::instance()->setting(QStringLiteral("tiling.excluded")).toStringList(); }
void Tiling::setExcluded(const QStringList& excluded) { WmMirror::instance()->configure(QStringLiteral("tiling.excluded"), excluded); }
QStringList Tiling::fullscreenScreens() const { return WmMirror::instance()->setting(QStringLiteral("tiling.fullscreenScreens")).toStringList(); }
QString Tiling::layout() const { return WmMirror::instance()->setting(QStringLiteral("tiling.layout")).toString(); }
void Tiling::setLayout(const QString& layout) { WmMirror::instance()->configure(QStringLiteral("tiling.layout"), layout); }
bool Tiling::smartSplit() const { return WmMirror::instance()->setting(QStringLiteral("tiling.smartSplit")).toBool(); }
void Tiling::setSmartSplit(bool smart) { WmMirror::instance()->configure(QStringLiteral("tiling.smartSplit"), smart); }
qint32 Tiling::forceSplit() const { return WmMirror::instance()->setting(QStringLiteral("tiling.forceSplit")).toInt(); }
void Tiling::setForceSplit(qint32 force) { WmMirror::instance()->configure(QStringLiteral("tiling.forceSplit"), force); }
double Tiling::defaultSplitRatio() const { return WmMirror::instance()->setting(QStringLiteral("tiling.defaultSplitRatio")).toDouble(); }
void Tiling::setDefaultSplitRatio(double ratio) { WmMirror::instance()->configure(QStringLiteral("tiling.defaultSplitRatio"), ratio); }
QString Tiling::masterNewStatus() const { return WmMirror::instance()->setting(QStringLiteral("tiling.masterNewStatus")).toString(); }
void Tiling::setMasterNewStatus(const QString& status) { WmMirror::instance()->configure(QStringLiteral("tiling.masterNewStatus"), status); }
bool Tiling::masterNewOnTop() const { return WmMirror::instance()->setting(QStringLiteral("tiling.masterNewOnTop")).toBool(); }
void Tiling::setMasterNewOnTop(bool onTop) { WmMirror::instance()->configure(QStringLiteral("tiling.masterNewOnTop"), onTop); }
QString Tiling::masterOrientation() const { return WmMirror::instance()->setting(QStringLiteral("tiling.masterOrientation")).toString(); }
void Tiling::setMasterOrientation(const QString& orientation) { WmMirror::instance()->configure(QStringLiteral("tiling.masterOrientation"), orientation); }
double Tiling::masterFactor() const { return WmMirror::instance()->setting(QStringLiteral("tiling.masterFactor")).toDouble(); }
void Tiling::setMasterFactor(double factor) { WmMirror::instance()->configure(QStringLiteral("tiling.masterFactor"), factor); }
double Tiling::scrollingColumnWidth() const { return WmMirror::instance()->setting(QStringLiteral("tiling.scrollingColumnWidth")).toDouble(); }
void Tiling::setScrollingColumnWidth(double width) { WmMirror::instance()->configure(QStringLiteral("tiling.scrollingColumnWidth"), width); }
QList<double> Tiling::scrollingPresets() const {
	QList<double> list;
	for (const auto& value: WmMirror::instance()->setting(QStringLiteral("tiling.scrollingPresets")).toList()) list.append(value.toDouble());
	return list;
}
void Tiling::setScrollingPresets(const QList<double>& presets) {
	QVariantList list;
	for (auto value: presets) list.append(value);
	WmMirror::instance()->configure(QStringLiteral("tiling.scrollingPresets"), list);
}
QString Tiling::scrollingCenter() const { return WmMirror::instance()->setting(QStringLiteral("tiling.scrollingCenter")).toString(); }
void Tiling::setScrollingCenter(const QString& center) { WmMirror::instance()->configure(QStringLiteral("tiling.scrollingCenter"), center); }

} // namespace qs::windows
