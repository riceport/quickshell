#include "super_drag_qml.hpp"

#include <qcolor.h>
#include <qlist.h>
#include <qstring.h>
#include <qstringlist.h>
#include <qvariant.h>

#include "wm_mirror.hpp"

namespace qs::windows {

SuperDrag::SuperDrag(QObject* parent): QObject(parent) {
	auto* mirror = WmMirror::instance();
	mirror->watchSettings(QStringLiteral("superDrag"));
	QObject::connect(mirror, &WmMirror::settingChanged, this, [this](const QString& key) {
		if (key == QStringLiteral("superDrag.enabled")) emit this->enabledChanged();
		else if (key == QStringLiteral("superDrag.focusFollowsMouse")) emit this->focusFollowsMouseChanged();
	});
}

bool SuperDrag::enabled() const { return WmMirror::instance()->setting(QStringLiteral("superDrag.enabled")).toBool(); }
void SuperDrag::setEnabled(bool enabled) { WmMirror::instance()->configure(QStringLiteral("superDrag.enabled"), enabled); }
bool SuperDrag::focusFollowsMouse() const { return WmMirror::instance()->setting(QStringLiteral("superDrag.focusFollowsMouse")).toBool(); }
void SuperDrag::setFocusFollowsMouse(bool enabled) { WmMirror::instance()->configure(QStringLiteral("superDrag.focusFollowsMouse"), enabled); }

} // namespace qs::windows
