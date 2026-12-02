#pragma once

#include <qhash.h>
#include <qobject.h>
#include <qtmetamacros.h>
#include <qtypes.h>

#include "../../toplevel/wlr_toplevel.hpp"

namespace qs::hyprland::ipc {

class HyprlandToplevelMappingManager: public QObject {
	Q_OBJECT;

public:
	explicit HyprlandToplevelMappingManager();

	static HyprlandToplevelMappingManager* instance();

	[[nodiscard]] quint64
	getToplevelAddress(qs::wayland::toplevel::wlr::ToplevelHandle* handle) const;

signals:
	void toplevelAddressed(qs::wayland::toplevel::wlr::ToplevelHandle* handle, quint64 address);

private slots:
	void onToplevelReady(qs::wayland::toplevel::wlr::ToplevelHandle* handle);
	void onToplevelDestroyed(QObject* object);

private:
	void assignAddress(qs::wayland::toplevel::wlr::ToplevelHandle* handle, quint64 address);
	QHash<wayland::toplevel::wlr::ToplevelHandle*, quint64> addresses;
};

} // namespace qs::hyprland::ipc
