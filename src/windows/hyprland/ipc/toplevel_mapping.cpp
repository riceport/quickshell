#include "toplevel_mapping.hpp"

#include <qobject.h>
#include <qtmetamacros.h>
#include <qtypes.h>

#include "../../toplevel/qml.hpp"
#include "../../toplevel/wlr_toplevel.hpp"
#include "../../wm_mirror.hpp"

using namespace qs::wayland::toplevel::wlr;

namespace qs::hyprland::ipc {

HyprlandToplevelMappingManager::HyprlandToplevelMappingManager() {
	qs::wayland::toplevel::ToplevelManager::instance();
	auto* mirror = qs::windows::WmMirror::instance();

	QObject::connect(
	    mirror,
	    &qs::windows::WmMirror::windowAdded,
	    this,
	    &HyprlandToplevelMappingManager::onToplevelReady
	);

	for (auto* window: mirror->windows()) {
		this->onToplevelReady(window);
	}
}

void HyprlandToplevelMappingManager::onToplevelReady(ToplevelHandle* handle) {
	QObject::connect(
	    handle,
	    &QObject::destroyed,
	    this,
	    &HyprlandToplevelMappingManager::onToplevelDestroyed
	);

	this->assignAddress(handle, handle->address());
}

void HyprlandToplevelMappingManager::assignAddress(ToplevelHandle* handle, quint64 address) {
	this->addresses.insert(handle, address);
	emit this->toplevelAddressed(handle, address);
}

void HyprlandToplevelMappingManager::onToplevelDestroyed(QObject* object) {
	this->addresses.remove(static_cast<ToplevelHandle*>(object)); // NOLINT
}

quint64 HyprlandToplevelMappingManager::getToplevelAddress(ToplevelHandle* handle) const {
	return this->addresses.value(handle);
}

HyprlandToplevelMappingManager* HyprlandToplevelMappingManager::instance() {
	static auto* instance = new HyprlandToplevelMappingManager();
	return instance;
}

} // namespace qs::hyprland::ipc
