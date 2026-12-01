#include "startup_gate.hpp"

#include <qcoreapplication.h>
#include <qnamespace.h>
#include <qobject.h>
#include <qpointer.h>
#include <qquickwindow.h>

namespace qs::windows::startup {

void watchWindow(QQuickWindow* window) {
	if (!awaitingFirstFrame() || window == nullptr) return;

	armFallback();

	QObject::connect(
	    window,
	    &QQuickWindow::frameSwapped,
	    QCoreApplication::instance(),
	    []() { noteFirstFrame(); },
	    static_cast<Qt::ConnectionType>(Qt::QueuedConnection | Qt::SingleShotConnection)
	);
}

} // namespace qs::windows::startup

namespace qs::windows {

StartupGate::StartupGate(QObject* parent): QObject(parent) {
	static QPointer<StartupGate> gate;
	gate = this;
	startup::setSettledListener([] {
		if (auto* current = gate.data()) emit current->settledChanged();
	});
}

} // namespace qs::windows
