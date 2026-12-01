#pragma once

#include <qobject.h>
#include <qqmlintegration.h>
#include <qtclasshelpermacros.h>
#include <qtmetamacros.h>

#include "system_swipe.hpp"

namespace qs::windows {

class TouchpadGestures: public QObject {
	Q_OBJECT;
	Q_PROPERTY(bool swipeEnabled READ swipeEnabled WRITE setSwipeEnabled NOTIFY swipeEnabledChanged);
	Q_PROPERTY(bool moveEnabled READ moveEnabled WRITE setMoveEnabled NOTIFY moveEnabledChanged);
	QML_ELEMENT;
	QML_SINGLETON;

public:
	explicit TouchpadGestures(QObject* parent = nullptr);
	~TouchpadGestures() override;
	Q_DISABLE_COPY_MOVE(TouchpadGestures);

	[[nodiscard]] bool swipeEnabled() const { return this->mSwipeEnabled; }
	void setSwipeEnabled(bool enabled);
	[[nodiscard]] bool moveEnabled() const { return this->mMoveEnabled; }
	void setMoveEnabled(bool enabled);

	Q_INVOKABLE void simulateSwipe(double distance, int durationMs);

signals:
	void swipeEnabledChanged();
	void moveEnabledChanged();
	void verticalSwiped();
	void pinched();

private:
	void onSystemSwipeChanged();
	void updateRequested();

	SystemSwipe systemSwipe;
	bool mSwipeEnabled = false;
	bool mMoveEnabled = false;
};

}
