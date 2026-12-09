#include "qml.hpp"

#include <qdebug.h>
#include <qlogging.h>
#include <qloggingcategory.h>
#include <qobject.h>
#include <qstring.h>
#include <qtmetamacros.h>

#include "../../core/logcat.hpp"
#include "device.hpp"
#include "../../network/enums.hpp"
#include "win_backend.hpp"

namespace qs::network {

namespace {
QS_LOGGING_CATEGORY(logNetwork, "quickshell.network", QtWarningMsg);
} // namespace

Networking::Networking(QObject* parent): QObject(parent) {
	auto* backend = new WinNetworkBackend(this);
	// clang-format off
	QObject::connect(backend, &WinNetworkBackend::deviceAdded, this, &Networking::deviceAdded);
	QObject::connect(backend, &WinNetworkBackend::deviceRemoved, this, &Networking::deviceRemoved);
	QObject::connect(this, &Networking::requestSetWifiEnabled, backend, &WinNetworkBackend::setWifiEnabled);
	QObject::connect(this, &Networking::requestCheckConnectivity, backend, &WinNetworkBackend::checkConnectivity);
	this->bindableWifiEnabled().setBinding([backend]() { return backend->bindableWifiEnabled().value(); });
	this->bindableWifiHardwareEnabled().setBinding([backend]() { return backend->bindableWifiHardwareEnabled().value(); });
	this->bindableConnectivity().setBinding([backend]() { return backend->bindableConnectivity().value(); });
	// clang-format on
	this->bCanCheckConnectivity = true;
	this->bConnectivityCheckEnabled = true;
	this->mBackend = backend;
	this->mBackendType = NetworkBackendType::NetworkManager;
	for (auto* device: backend->findChildren<NetworkDevice*>(Qt::FindDirectChildrenOnly)) this->deviceAdded(device);
}

Networking* Networking::instance() {
	static Networking* instance = new Networking(); // NOLINT
	return instance;
}

void Networking::deviceAdded(NetworkDevice* dev) { this->mDevices.insertObject(dev); }
void Networking::deviceRemoved(NetworkDevice* dev) { this->mDevices.removeObject(dev); }

void Networking::checkConnectivity() {
	if (!this->bConnectivityCheckEnabled || !this->bCanCheckConnectivity) return;
	emit this->requestCheckConnectivity();
}

void Networking::setWifiEnabled(bool enabled) {
	if (this->bWifiEnabled == enabled) return;
	emit this->requestSetWifiEnabled(enabled);
}

void Networking::setConnectivityCheckEnabled(bool enabled) {
	if (this->bConnectivityCheckEnabled == enabled) return;
	qCWarning(logNetwork) << "Windows always checks connectivity; it cannot be turned off from the shell";
	emit this->requestSetConnectivityCheckEnabled(enabled);
}

NetworkingQml::NetworkingQml(QObject* parent): QObject(parent) {
	// clang-format off
	QObject::connect(Networking::instance(), &Networking::wifiEnabledChanged, this, &NetworkingQml::wifiEnabledChanged);
	QObject::connect(Networking::instance(), &Networking::wifiHardwareEnabledChanged, this, &NetworkingQml::wifiHardwareEnabledChanged);
	QObject::connect(Networking::instance(), &Networking::canCheckConnectivityChanged, this, &NetworkingQml::canCheckConnectivityChanged);
	QObject::connect(Networking::instance(), &Networking::connectivityCheckEnabledChanged, this, &NetworkingQml::connectivityCheckEnabledChanged);
	QObject::connect(Networking::instance(), &Networking::connectivityChanged, this, &NetworkingQml::connectivityChanged);
	// clang-format on
}

void NetworkingQml::checkConnectivity() { Networking::instance()->checkConnectivity(); }

} // namespace qs::network
