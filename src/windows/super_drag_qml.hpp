#pragma once

#include <qobject.h>
#include <qqmlintegration.h>
#include <qtmetamacros.h>

#include "super_drag.hpp"

namespace qs::windows {

class SuperDrag: public QObject {
	Q_OBJECT;
	QML_ELEMENT;
	QML_SINGLETON;
	Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged);
	Q_PROPERTY(bool focusFollowsMouse READ focusFollowsMouse WRITE setFocusFollowsMouse NOTIFY focusFollowsMouseChanged);

public:
	explicit SuperDrag(QObject* parent = nullptr);

	[[nodiscard]] bool enabled() const;
	void setEnabled(bool enabled);
	[[nodiscard]] bool focusFollowsMouse() const;
	void setFocusFollowsMouse(bool enabled);

signals:
	void enabledChanged();
	void focusFollowsMouseChanged();
};

} // namespace qs::windows
