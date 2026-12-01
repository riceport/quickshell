#pragma once

#include <qobject.h>
#include <qqmlintegration.h>
#include <qtmetamacros.h>

#include <qlist.h>
#include <qstring.h>
#include <qstringlist.h>

namespace qs::windows {

class Tiling: public QObject {
	Q_OBJECT;
	QML_ELEMENT;
	QML_SINGLETON;
	// clang-format off
	Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged);
	Q_PROPERTY(bool suppressWindowShadows READ suppressWindowShadows WRITE setSuppressWindowShadows NOTIFY suppressWindowShadowsChanged);
	Q_PROPERTY(bool animateMoves READ animateMoves WRITE setAnimateMoves NOTIFY animateMovesChanged);
	Q_PROPERTY(bool environmentChanging READ environmentChanging WRITE setEnvironmentChanging);
	Q_PROPERTY(qint32 gapsIn READ gapsIn WRITE setGapsIn NOTIFY gapsInChanged);
	Q_PROPERTY(qint32 gapsOut READ gapsOut WRITE setGapsOut NOTIFY gapsOutChanged);
	Q_PROPERTY(bool preserveSplit READ preserveSplit WRITE setPreserveSplit NOTIFY preserveSplitChanged);
	Q_PROPERTY(QStringList excluded READ excluded WRITE setExcluded NOTIFY excludedChanged);
	Q_PROPERTY(QStringList fullscreenScreens READ fullscreenScreens NOTIFY fullscreenScreensChanged);
	Q_PROPERTY(QString layout READ layout WRITE setLayout NOTIFY layoutChanged);
	Q_PROPERTY(bool smartSplit READ smartSplit WRITE setSmartSplit NOTIFY smartSplitChanged);
	Q_PROPERTY(qint32 forceSplit READ forceSplit WRITE setForceSplit NOTIFY forceSplitChanged);
	Q_PROPERTY(double defaultSplitRatio READ defaultSplitRatio WRITE setDefaultSplitRatio NOTIFY defaultSplitRatioChanged);
	Q_PROPERTY(QString masterNewStatus READ masterNewStatus WRITE setMasterNewStatus NOTIFY masterNewStatusChanged);
	Q_PROPERTY(bool masterNewOnTop READ masterNewOnTop WRITE setMasterNewOnTop NOTIFY masterNewOnTopChanged);
	Q_PROPERTY(QString masterOrientation READ masterOrientation WRITE setMasterOrientation NOTIFY masterOrientationChanged);
	Q_PROPERTY(double masterFactor READ masterFactor WRITE setMasterFactor NOTIFY masterFactorChanged);
	Q_PROPERTY(double scrollingColumnWidth READ scrollingColumnWidth WRITE setScrollingColumnWidth NOTIFY scrollingColumnWidthChanged);
	Q_PROPERTY(QList<double> scrollingPresets READ scrollingPresets WRITE setScrollingPresets NOTIFY scrollingPresetsChanged);
	Q_PROPERTY(QString scrollingCenter READ scrollingCenter WRITE setScrollingCenter NOTIFY scrollingCenterChanged);
	// clang-format on

public:
	explicit Tiling(QObject* parent = nullptr);

	Q_INVOKABLE void relayout();
	Q_INVOKABLE void expectBarSpace(const QString& screenName, bool top, int reserved);

	[[nodiscard]] bool enabled() const;
	void setEnabled(bool enabled);
	[[nodiscard]] bool suppressWindowShadows() const;
	void setSuppressWindowShadows(bool suppress);
	[[nodiscard]] bool animateMoves() const;
	void setAnimateMoves(bool animate);
	[[nodiscard]] bool environmentChanging() const;
	void setEnvironmentChanging(bool changing);
	[[nodiscard]] qint32 gapsIn() const;
	void setGapsIn(qint32 gaps);
	[[nodiscard]] qint32 gapsOut() const;
	void setGapsOut(qint32 gaps);
	[[nodiscard]] bool preserveSplit() const;
	void setPreserveSplit(bool preserve);
	[[nodiscard]] QStringList excluded() const;
	[[nodiscard]] QStringList fullscreenScreens() const;
	void setExcluded(const QStringList& excluded);
	[[nodiscard]] QString layout() const;
	void setLayout(const QString& layout);
	[[nodiscard]] bool smartSplit() const;
	void setSmartSplit(bool smart);
	[[nodiscard]] qint32 forceSplit() const;
	void setForceSplit(qint32 force);
	[[nodiscard]] double defaultSplitRatio() const;
	void setDefaultSplitRatio(double ratio);
	[[nodiscard]] QString masterNewStatus() const;
	void setMasterNewStatus(const QString& status);
	[[nodiscard]] bool masterNewOnTop() const;
	void setMasterNewOnTop(bool onTop);
	[[nodiscard]] QString masterOrientation() const;
	void setMasterOrientation(const QString& orientation);
	[[nodiscard]] double masterFactor() const;
	void setMasterFactor(double factor);
	[[nodiscard]] double scrollingColumnWidth() const;
	void setScrollingColumnWidth(double width);
	[[nodiscard]] QList<double> scrollingPresets() const;
	void setScrollingPresets(const QList<double>& presets);
	[[nodiscard]] QString scrollingCenter() const;
	void setScrollingCenter(const QString& center);

signals:
	void enabledChanged();
	void suppressWindowShadowsChanged();
	void animateMovesChanged();
	void gapsInChanged();
	void gapsOutChanged();
	void preserveSplitChanged();
	void excludedChanged();
	void fullscreenScreensChanged();
	void fullscreenConflict(const QString& appId, const QString& title, bool exclusive);
	void layoutChanged();
	void smartSplitChanged();
	void forceSplitChanged();
	void defaultSplitRatioChanged();
	void masterNewStatusChanged();
	void masterNewOnTopChanged();
	void masterOrientationChanged();
	void masterFactorChanged();
	void scrollingColumnWidthChanged();
	void scrollingPresetsChanged();
	void scrollingCenterChanged();
};

} // namespace qs::windows
