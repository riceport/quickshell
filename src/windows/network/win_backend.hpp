#pragma once

#include <winsock2.h>
#include <windows.h>

#include <qbytearray.h>
#include <qhash.h>
#include <qobject.h>
#include <qproperty.h>
#include <qstring.h>
#include <qtimer.h>
#include <qtmetamacros.h>

#include "../../network/enums.hpp"
#include "qml.hpp"

namespace qs::network {

class NetworkDevice;
class Network;
class WifiDevice;
class WifiNetwork;
class WiredDevice;

class WinNetworkBackend: public NetworkBackend {
	Q_OBJECT;

public:
	explicit WinNetworkBackend(QObject* parent = nullptr);
	~WinNetworkBackend() override;
	Q_DISABLE_COPY_MOVE(WinNetworkBackend);

	[[nodiscard]] bool isAvailable() const override { return true; }

	QBindable<bool> bindableWifiEnabled() { return &this->bWifiEnabled; }
	QBindable<bool> bindableWifiHardwareEnabled() { return &this->bWifiHardwareEnabled; }
	QBindable<NetworkConnectivity::Enum> bindableConnectivity() { return &this->bConnectivity; }

	void wlanNotification(DWORD source, DWORD code, GUID guid, DWORD reason, QByteArray ssid);
	void scheduleRefresh();
	void refreshConnectivity();

public slots:
	void setWifiEnabled(bool enabled);
	void checkConnectivity();

signals:
	void deviceAdded(qs::network::NetworkDevice* device);
	void deviceRemoved(qs::network::NetworkDevice* device);
	void wifiEnabledChanged();
	void wifiHardwareEnabledChanged();
	void connectivityChanged();

private:
	struct WifiInterface {
		GUID guid {};
		WifiDevice* device = nullptr;
		QHash<QByteArray, WifiNetwork*> networks;
		QByteArray connected;
		QByteArray pending;
	};

	struct WiredInterface {
		WiredDevice* device = nullptr;
		Network* network = nullptr;
	};

	void refresh();
	void refreshWifi();
	void refreshWifiInterface(WifiInterface& wifi);
	void refreshWired();
	void refreshRadio();
	void scan();
	WifiInterface* wifiFor(const GUID& guid);
	WifiInterface* wifiFor(const WifiDevice* device);
	WifiNetwork* addWifiNetwork(WifiInterface& wifi, const QByteArray& ssid);
	void connectNetwork(WifiDevice* device, const QByteArray& ssid, const QString& psk);
	void disconnectDevice(WifiDevice* device);
	void forgetNetwork(WifiDevice* device, const QByteArray& ssid);

	HANDLE wlan = nullptr;
	HANDLE interfaceNotification = nullptr;
	HANDLE connectivityNotification = nullptr;
	QHash<QString, WifiInterface> wifis;
	QHash<quint64, WiredInterface> wireds;
	QTimer refreshTimer;
	QTimer scanTimer;

	// clang-format off
	Q_OBJECT_BINDABLE_PROPERTY(WinNetworkBackend, bool, bWifiEnabled, &WinNetworkBackend::wifiEnabledChanged);
	Q_OBJECT_BINDABLE_PROPERTY(WinNetworkBackend, bool, bWifiHardwareEnabled, &WinNetworkBackend::wifiHardwareEnabledChanged);
	Q_OBJECT_BINDABLE_PROPERTY(WinNetworkBackend, NetworkConnectivity::Enum, bConnectivity, &WinNetworkBackend::connectivityChanged);
	// clang-format on
};

} // namespace qs::network
