#include "touchpad_gestures.hpp"

#include <qobject.h>
#include <qpointer.h>

#include "system_swipe.hpp"
#include "wm_mirror.hpp"

namespace qs::windows {

namespace {
QPointer<TouchpadGestures> gSwiping; // NOLINT
}

TouchpadGestures::TouchpadGestures(QObject* parent): QObject(parent) {
	auto* mirror = WmMirror::instance();
	QObject::connect(mirror, &WmMirror::verticalSwiped, this, [this]() {
		if (gSwiping == this) emit this->verticalSwiped();
	});
	QObject::connect(mirror, &WmMirror::pinched, this, [this]() {
		if (gSwiping == this) emit this->pinched();
	});
	QObject::connect(
	    &this->systemSwipe,
	    &SystemSwipe::suppressedChanged,
	    this,
	    &TouchpadGestures::onSystemSwipeChanged
	);
}

TouchpadGestures::~TouchpadGestures() {
	this->setSwipeEnabled(false);
	this->setMoveEnabled(false);
}

void TouchpadGestures::setSwipeEnabled(bool enabled) {
	if (enabled == this->mSwipeEnabled) return;
	this->mSwipeEnabled = enabled;
	this->updateRequested();
	emit this->swipeEnabledChanged();
}

void TouchpadGestures::setMoveEnabled(bool enabled) {
	if (enabled == this->mMoveEnabled) return;
	this->mMoveEnabled = enabled;
	this->updateRequested();
	emit this->moveEnabledChanged();
}

void TouchpadGestures::updateRequested() {
	auto fingers = (this->mSwipeEnabled ? SystemSwipe::FourFingers : 0)
	             | (this->mMoveEnabled ? SystemSwipe::ThreeFingers : 0);
	if (fingers != 0 && gSwiping != this) {
		if (auto* other = gSwiping.data()) {
			other->setSwipeEnabled(false);
			other->setMoveEnabled(false);
		}
		gSwiping = this;
	} else if (fingers == 0 && gSwiping == this) {
		gSwiping = nullptr;
	}
	this->systemSwipe.setRequested(fingers);
}

void TouchpadGestures::onSystemSwipeChanged() {
	if (gSwiping != this && gSwiping != nullptr) return;
	auto fingers = this->systemSwipe.suppressed();
	WmMirror::instance()->setTouchpadFingers(
	    (fingers & SystemSwipe::FourFingers) != 0,
	    (fingers & SystemSwipe::ThreeFingers) != 0
	);
}

void TouchpadGestures::simulateSwipe(double distance, int durationMs) {
	WmMirror::instance()->simulateSwipe(distance, durationMs);
}

} // namespace qs::windows
