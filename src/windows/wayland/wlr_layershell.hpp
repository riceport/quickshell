#pragma once

#include <qobject.h>
#include <qqmlintegration.h>
#include <qstring.h>
#include <qtclasshelpermacros.h>
#include <qtmetamacros.h>
#include <qtypes.h>

#include "../../core/doc.hpp"
#include "../panel_window.hpp"

namespace qs::wayland::layershell {

namespace WlrLayer { // NOLINT
Q_NAMESPACE;
QML_ELEMENT;

enum Enum : quint8 {
	Background = 0,
	Bottom = 1,
	Top = 2,
	Overlay = 3,
};
Q_ENUM_NS(Enum);

} // namespace WlrLayer

namespace WlrKeyboardFocus { // NOLINT
Q_NAMESPACE;
QML_ELEMENT;

enum Enum : quint8 {
	None = 0,
	Exclusive = 1,
	OnDemand = 2,
};
Q_ENUM_NS(Enum);

} // namespace WlrKeyboardFocus

class WlrLayershell: public QObject {
	// clang-format off
	Q_OBJECT;
	Q_PROPERTY(qs::wayland::layershell::WlrLayer::Enum layer READ layer WRITE setLayer NOTIFY layerChanged);
	Q_PROPERTY(QString namespace READ ns WRITE setNamespace NOTIFY namespaceChanged);
	Q_PROPERTY(qs::wayland::layershell::WlrKeyboardFocus::Enum keyboardFocus READ keyboardFocus WRITE setKeyboardFocus NOTIFY keyboardFocusChanged);
	QSDOC_HIDE Q_PROPERTY(Anchors anchors READ anchors WRITE setAnchors NOTIFY anchorsChanged);
	QSDOC_HIDE Q_PROPERTY(qint32 exclusiveZone READ exclusiveZone WRITE setExclusiveZone NOTIFY exclusiveZoneChanged);
	QSDOC_HIDE Q_PROPERTY(ExclusionMode::Enum exclusionMode READ exclusionMode WRITE setExclusionMode NOTIFY exclusionModeChanged);
	QSDOC_HIDE Q_PROPERTY(Margins margins READ margins WRITE setMargins NOTIFY marginsChanged);
	QSDOC_HIDE Q_PROPERTY(bool aboveWindows READ aboveWindows WRITE setAboveWindows NOTIFY layerChanged);
	QSDOC_HIDE Q_PROPERTY(bool focusable READ focusable WRITE setFocusable NOTIFY keyboardFocusChanged);
	QML_ATTACHED(WlrLayershell);
	QML_NAMED_ELEMENT(WlrLayershell);
	QML_UNCREATABLE("WlrLayershell is only available as an attached object on Windows.");
	// clang-format on

public:
	explicit WlrLayershell(qs::windows::WinPanelWindow* panel);
	Q_DISABLE_COPY_MOVE(WlrLayershell);

	[[nodiscard]] WlrLayer::Enum layer() const;
	void setLayer(WlrLayer::Enum layer);

	[[nodiscard]] QString ns() const;
	void setNamespace(const QString& ns);

	[[nodiscard]] WlrKeyboardFocus::Enum keyboardFocus() const;
	void setKeyboardFocus(WlrKeyboardFocus::Enum focus);

	[[nodiscard]] Anchors anchors() const { return this->panel->anchors(); }
	void setAnchors(Anchors anchors) { this->panel->setAnchors(anchors); }

	[[nodiscard]] qint32 exclusiveZone() const { return this->panel->exclusiveZone(); }
	void setExclusiveZone(qint32 zone) { this->panel->setExclusiveZone(zone); }

	[[nodiscard]] ExclusionMode::Enum exclusionMode() const { return this->panel->exclusionMode(); }
	void setExclusionMode(ExclusionMode::Enum mode) { this->panel->setExclusionMode(mode); }

	[[nodiscard]] Margins margins() const { return this->panel->margins(); }
	void setMargins(Margins margins) { this->panel->setMargins(margins); }

	[[nodiscard]] bool aboveWindows() const { return this->panel->aboveWindows(); }
	void setAboveWindows(bool above) { this->panel->setAboveWindows(above); }

	[[nodiscard]] bool focusable() const { return this->panel->focusable(); }
	void setFocusable(bool focusable) { this->panel->setFocusable(focusable); }

	static WlrLayershell* qmlAttachedProperties(QObject* object);

signals:
	void layerChanged();
	void namespaceChanged();
	void keyboardFocusChanged();
	void anchorsChanged();
	void exclusiveZoneChanged();
	void exclusionModeChanged();
	void marginsChanged();

private:
	qs::windows::WinPanelWindow* panel;
};

} // namespace qs::wayland::layershell
