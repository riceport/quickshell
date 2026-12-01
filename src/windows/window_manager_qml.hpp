#pragma once

#include <qobject.h>
#include <qqmlintegration.h>
#include <qtmetamacros.h>

#include <qcolor.h>
#include <qstring.h>

namespace qs::windows {

class WindowManager: public QObject {
	Q_OBJECT;
	QML_ELEMENT;
	QML_SINGLETON;
	// clang-format off
	Q_PROPERTY(bool decorationsSupported READ decorationsSupported CONSTANT);
	Q_PROPERTY(QString borders READ borders WRITE setBorders NOTIFY bordersChanged);
	Q_PROPERTY(QColor activeBorderColor READ activeBorderColor WRITE setActiveBorderColor NOTIFY activeBorderColorChanged);
	Q_PROPERTY(QColor inactiveBorderColor READ inactiveBorderColor WRITE setInactiveBorderColor NOTIFY inactiveBorderColorChanged);
	Q_PROPERTY(QString corners READ corners WRITE setCorners NOTIFY cornersChanged);
	Q_PROPERTY(int cornerRadius READ cornerRadius WRITE setCornerRadius NOTIFY cornerRadiusChanged);
	Q_PROPERTY(qreal activeOpacity READ activeOpacity WRITE setActiveOpacity NOTIFY activeOpacityChanged);
	Q_PROPERTY(qreal inactiveOpacity READ inactiveOpacity WRITE setInactiveOpacity NOTIFY inactiveOpacityChanged);
	Q_PROPERTY(bool workspaceBackAndForth READ workspaceBackAndForth WRITE setWorkspaceBackAndForth NOTIFY workspaceBackAndForthChanged);
	Q_PROPERTY(qint32 warpOnChangeWorkspace READ warpOnChangeWorkspace WRITE setWarpOnChangeWorkspace NOTIFY warpOnChangeWorkspaceChanged);
	Q_PROPERTY(bool hideDesktopPopup READ hideDesktopPopup WRITE setHideDesktopPopup NOTIFY hideDesktopPopupChanged);
	Q_PROPERTY(bool removeEmptyDesktops READ removeEmptyDesktops WRITE setRemoveEmptyDesktops NOTIFY removeEmptyDesktopsChanged);
	Q_PROPERTY(bool windowRules READ windowRules WRITE setWindowRules NOTIFY windowRulesChanged);
	Q_PROPERTY(bool dimInactive READ dimInactive WRITE setDimInactive NOTIFY dimInactiveChanged);
	// clang-format on

public:
	explicit WindowManager(QObject* parent = nullptr);

	[[nodiscard]] static bool decorationsSupported();
	[[nodiscard]] QString borders() const;
	void setBorders(const QString& borders);
	[[nodiscard]] QColor activeBorderColor() const;
	void setActiveBorderColor(const QColor& color);
	[[nodiscard]] QColor inactiveBorderColor() const;
	void setInactiveBorderColor(const QColor& color);
	[[nodiscard]] QString corners() const;
	void setCorners(const QString& corners);
	[[nodiscard]] int cornerRadius() const;
	void setCornerRadius(int radius);
	[[nodiscard]] qreal activeOpacity() const;
	void setActiveOpacity(qreal opacity);
	[[nodiscard]] qreal inactiveOpacity() const;
	void setInactiveOpacity(qreal opacity);
	[[nodiscard]] bool workspaceBackAndForth() const;
	void setWorkspaceBackAndForth(bool enabled);
	[[nodiscard]] qint32 warpOnChangeWorkspace() const;
	void setWarpOnChangeWorkspace(qint32 mode);
	[[nodiscard]] bool hideDesktopPopup() const;
	void setHideDesktopPopup(bool enabled);
	[[nodiscard]] bool removeEmptyDesktops() const;
	void setRemoveEmptyDesktops(bool enabled);
	[[nodiscard]] bool windowRules() const;
	void setWindowRules(bool enabled);
	[[nodiscard]] bool dimInactive() const;
	void setDimInactive(bool enabled);

signals:
	void bordersChanged();
	void activeBorderColorChanged();
	void inactiveBorderColorChanged();
	void cornersChanged();
	void cornerRadiusChanged();
	void activeOpacityChanged();
	void inactiveOpacityChanged();
	void workspaceBackAndForthChanged();
	void warpOnChangeWorkspaceChanged();
	void hideDesktopPopupChanged();
	void removeEmptyDesktopsChanged();
	void windowRulesChanged();
	void dimInactiveChanged();
};

} // namespace qs::windows
