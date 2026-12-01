#include "super_drag_qml.hpp"

#include "super_drag.hpp"
#include "elevated_helper/client.hpp"
#include "dwindle_scene.hpp"
#include "shell_bridge.hpp"
#include "scratchpad.hpp"
#include "tiling.hpp"
#include "window_motion.hpp"
#include "virtual_desktops.hpp"
#include "util.hpp"
#include "window_snap.hpp"
#include "window_tracker.hpp"

namespace qs::windows {

SuperDrag::SuperDrag(QObject* parent): QObject(parent) {
	QObject::connect(
	    SuperDragManager::instance(),
	    &SuperDragManager::focusFollowsMouseChanged,
	    this,
	    &SuperDrag::focusFollowsMouseChanged
	);
	QObject::connect(
	    SuperDragManager::instance(),
	    &SuperDragManager::enabledChanged,
	    this,
	    &SuperDrag::enabledChanged
	);
}

bool SuperDrag::enabled() const { return SuperDragManager::instance()->enabled(); }
void SuperDrag::setEnabled(bool enabled) { SuperDragManager::instance()->setEnabled(enabled); }

bool SuperDrag::focusFollowsMouse() const { return SuperDragManager::instance()->focusFollowsMouse(); }
void SuperDrag::setFocusFollowsMouse(bool enabled) { SuperDragManager::instance()->setFocusFollowsMouse(enabled); }

} // namespace qs::windows
