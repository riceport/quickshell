#include "win_backend.hpp"

#include <winsock2.h>
#include <ws2ipdef.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <windows.h>
#include <combaseapi.h>
#include <wlanapi.h>

#include <algorithm>
#include <memory>
#include <vector>

#include <qbytearray.h>
#include <qcoreapplication.h>
#include <qlogging.h>
#include <qloggingcategory.h>
#include <qobject.h>
#include <qpointer.h>
#include <qset.h>
#include <qstring.h>
#include <qstringlist.h>

#include "../../core/logcat.hpp"
#include "../../network/enums.hpp"
#include "device.hpp"
#include "network.hpp"
#include "wifi.hpp"
#include "wired.hpp"

namespace qs::network {

namespace {
QS_LOGGING_CATEGORY(logWinNetwork, "quickshell.network.windows", QtWarningMsg);

constexpr int REFRESH_DELAY_MS = 150;
constexpr int SCAN_INTERVAL_MS = 10000;

struct WlanMemory {
	void operator()(void* data) const { WlanFreeMemory(data); }
};

template <typename T>
using WlanBuffer = std::unique_ptr<T, WlanMemory>;

QString guidKey(const GUID& guid) {
	wchar_t text[64] = {};
	StringFromGUID2(guid, text, 64);
	return QString::fromWCharArray(text);
}

QByteArray ssidBytes(const DOT11_SSID& ssid) {
	return {reinterpret_cast<const char*>(ssid.ucSSID), static_cast<qsizetype>(std::min<ULONG>(ssid.uSSIDLength, DOT11_SSID_MAX_LENGTH))};
}

DOT11_SSID dot11Ssid(const QByteArray& ssid) {
	DOT11_SSID result {};
	result.uSSIDLength = static_cast<ULONG>(std::min<qsizetype>(ssid.size(), DOT11_SSID_MAX_LENGTH));
	std::copy_n(ssid.constData(), result.uSSIDLength, result.ucSSID);
	return result;
}

QString xmlEscaped(const QString& text) { return text.toHtmlEscaped(); }

QString macAddress(const BYTE* bytes, ULONG length) {
	QStringList parts;
	for (ULONG i = 0; i < length; ++i) parts.append(QStringLiteral("%1").arg(bytes[i], 2, 16, QLatin1Char('0')).toUpper());
	return parts.join(u':');
}

QString interfaceAlias(const NET_LUID& luid) {
	wchar_t alias[NDIS_IF_MAX_STRING_SIZE + 1] = {};
	if (ConvertInterfaceLuidToAlias(&luid, alias, NDIS_IF_MAX_STRING_SIZE + 1) != NO_ERROR) return {};
	return QString::fromWCharArray(alias);
}

WifiSecurityType::Enum securityType(DOT11_AUTH_ALGORITHM algorithm, bool secured) {
	switch (algorithm) {
	case DOT11_AUTH_ALGO_80211_OPEN: return secured ? WifiSecurityType::StaticWep : WifiSecurityType::Open;
	case DOT11_AUTH_ALGO_80211_SHARED_KEY: return WifiSecurityType::StaticWep;
	case DOT11_AUTH_ALGO_WPA: return WifiSecurityType::WpaEap;
	case DOT11_AUTH_ALGO_WPA_PSK: return WifiSecurityType::WpaPsk;
	case DOT11_AUTH_ALGO_RSNA: return WifiSecurityType::Wpa2Eap;
	case DOT11_AUTH_ALGO_RSNA_PSK: return WifiSecurityType::Wpa2Psk;
	case DOT11_AUTH_ALGO_WPA3: return WifiSecurityType::Wpa3SuiteB192;
	case DOT11_AUTH_ALGO_WPA3_SAE: return WifiSecurityType::Sae;
	case DOT11_AUTH_ALGO_OWE: return WifiSecurityType::Owe;
	default: return WifiSecurityType::Unknown;
	}
}

ConnectionState::Enum interfaceState(WLAN_INTERFACE_STATE state) {
	switch (state) {
	case wlan_interface_state_connected: return ConnectionState::Connected;
	case wlan_interface_state_associating:
	case wlan_interface_state_discovering:
	case wlan_interface_state_authenticating: return ConnectionState::Connecting;
	case wlan_interface_state_disconnecting: return ConnectionState::Disconnecting;
	default: return ConnectionState::Disconnected;
	}
}

template <typename T>
WlanBuffer<T> queryInterface(HANDLE wlan, const GUID& guid, WLAN_INTF_OPCODE opcode) {
	DWORD size = 0;
	void* data = nullptr;
	if (WlanQueryInterface(wlan, &guid, opcode, nullptr, &size, &data, nullptr) != ERROR_SUCCESS) return {};
	return WlanBuffer<T>(static_cast<T*>(data));
}

QPointer<WinNetworkBackend>& liveBackend() {
	static QPointer<WinNetworkBackend> backend;
	return backend;
}

void CALLBACK onWlanNotification(PWLAN_NOTIFICATION_DATA data, PVOID /*context*/) {
	if (data == nullptr) return;
	DWORD reason = WLAN_REASON_CODE_SUCCESS;
	QByteArray ssid;
	if (data->NotificationSource == WLAN_NOTIFICATION_SOURCE_ACM
	    && (data->NotificationCode == wlan_notification_acm_connection_complete
	        || data->NotificationCode == wlan_notification_acm_connection_attempt_fail)
	    && data->dwDataSize >= sizeof(WLAN_CONNECTION_NOTIFICATION_DATA) && data->pData != nullptr)
	{
		const auto* connection = static_cast<const WLAN_CONNECTION_NOTIFICATION_DATA*>(data->pData);
		reason = connection->wlanReasonCode;
		ssid = ssidBytes(connection->dot11Ssid);
	}
	const auto source = data->NotificationSource;
	const auto code = data->NotificationCode;
	const auto guid = data->InterfaceGuid;
	QMetaObject::invokeMethod(QCoreApplication::instance(), [=] {
		if (auto* backend = liveBackend().data()) backend->wlanNotification(source, code, guid, reason, ssid);
	}, Qt::QueuedConnection);
}

void NETIOAPI_API_ onInterfaceChange(PVOID /*context*/, PMIB_IPINTERFACE_ROW /*row*/, MIB_NOTIFICATION_TYPE /*type*/) {
	QMetaObject::invokeMethod(QCoreApplication::instance(), [] {
		if (auto* backend = liveBackend().data()) backend->scheduleRefresh();
	}, Qt::QueuedConnection);
}

void NETIOAPI_API_ onConnectivityChange(PVOID /*context*/, NL_NETWORK_CONNECTIVITY_HINT /*hint*/) {
	QMetaObject::invokeMethod(QCoreApplication::instance(), [] {
		if (auto* backend = liveBackend().data()) backend->refreshConnectivity();
	}, Qt::QueuedConnection);
}

} // namespace

WinNetworkBackend::WinNetworkBackend(QObject* parent): NetworkBackend(parent) {
	liveBackend() = this;
	this->refreshTimer.setSingleShot(true);
	this->refreshTimer.setInterval(REFRESH_DELAY_MS);
	QObject::connect(&this->refreshTimer, &QTimer::timeout, this, &WinNetworkBackend::refresh);
	this->scanTimer.setInterval(SCAN_INTERVAL_MS);
	QObject::connect(&this->scanTimer, &QTimer::timeout, this, &WinNetworkBackend::scan);

	DWORD version = 0;
	if (WlanOpenHandle(2, nullptr, &version, &this->wlan) == ERROR_SUCCESS) {
		WlanRegisterNotification(
		    this->wlan,
		    WLAN_NOTIFICATION_SOURCE_ACM | WLAN_NOTIFICATION_SOURCE_MSM,
		    TRUE,
		    onWlanNotification,
		    nullptr,
		    nullptr,
		    nullptr
		);
	} else {
		this->wlan = nullptr;
		qCWarning(logWinNetwork) << "WLAN service is not available; only wired devices will be listed";
	}
	NotifyIpInterfaceChange(AF_UNSPEC, onInterfaceChange, nullptr, FALSE, &this->interfaceNotification);
	NotifyNetworkConnectivityHintChange(onConnectivityChange, nullptr, FALSE, &this->connectivityNotification);

	this->refresh();
	this->refreshConnectivity();
}

WinNetworkBackend::~WinNetworkBackend() {
	liveBackend() = nullptr;
	if (this->connectivityNotification != nullptr) CancelMibChangeNotify2(this->connectivityNotification);
	if (this->interfaceNotification != nullptr) CancelMibChangeNotify2(this->interfaceNotification);
	if (this->wlan != nullptr) {
		WlanRegisterNotification(this->wlan, WLAN_NOTIFICATION_SOURCE_NONE, TRUE, nullptr, nullptr, nullptr, nullptr);
		WlanCloseHandle(this->wlan, nullptr);
	}
}

void WinNetworkBackend::scheduleRefresh() {
	if (!this->refreshTimer.isActive()) this->refreshTimer.start();
}

void WinNetworkBackend::refresh() {
	this->refreshWifi();
	this->refreshWired();
	this->refreshRadio();
}

void WinNetworkBackend::wlanNotification(DWORD source, DWORD code, GUID guid, DWORD reason, QByteArray ssid) {
	if (source == WLAN_NOTIFICATION_SOURCE_ACM
	    && (code == wlan_notification_acm_connection_complete || code == wlan_notification_acm_connection_attempt_fail)
	    && reason != WLAN_REASON_CODE_SUCCESS)
	{
		if (auto* wifi = this->wifiFor(guid)) {
			if (auto* network = wifi->networks.value(ssid)) {
				const auto secrets = reason >= WLAN_REASON_CODE_MSMSEC_BASE && reason <= WLAN_REASON_CODE_MSMSEC_END;
				emit network->connectionFailed(secrets ? ConnectionFailReason::NoSecrets : ConnectionFailReason::WifiClientFailed);
			}
			if (wifi->pending == ssid) wifi->pending.clear();
		}
	}
	if (source == WLAN_NOTIFICATION_SOURCE_ACM && code == wlan_notification_acm_connection_complete && reason == WLAN_REASON_CODE_SUCCESS) {
		if (auto* wifi = this->wifiFor(guid)) wifi->pending.clear();
	}
	this->scheduleRefresh();
}

WinNetworkBackend::WifiInterface* WinNetworkBackend::wifiFor(const GUID& guid) {
	const auto it = this->wifis.find(guidKey(guid));
	return it == this->wifis.end() ? nullptr : &it.value();
}

WinNetworkBackend::WifiInterface* WinNetworkBackend::wifiFor(const WifiDevice* device) {
	for (auto& wifi: this->wifis) {
		if (wifi.device == device) return &wifi;
	}
	return nullptr;
}

void WinNetworkBackend::refreshWifi() {
	if (this->wlan == nullptr) return;
	WLAN_INTERFACE_INFO_LIST* raw = nullptr;
	if (WlanEnumInterfaces(this->wlan, nullptr, &raw) != ERROR_SUCCESS) return;
	const WlanBuffer<WLAN_INTERFACE_INFO_LIST> list(raw);

	QSet<QString> present;
	for (DWORD i = 0; i < list->dwNumberOfItems; ++i) {
		const auto& info = list->InterfaceInfo[i];
		const auto key = guidKey(info.InterfaceGuid);
		present.insert(key);
		auto it = this->wifis.find(key);
		if (it == this->wifis.end()) {
			WifiInterface wifi;
			wifi.guid = info.InterfaceGuid;
			wifi.device = new WifiDevice(this);
			auto* device = wifi.device;
			device->bindableMode().setValue(WifiDeviceMode::Station);
			device->bindableAutoconnect().setValue(true);
			device->bindableNmManaged().setValue(true);
			QObject::connect(device, &WifiDevice::requestDisconnect, this, [this, device] { this->disconnectDevice(device); });
			QObject::connect(device, &WifiDevice::scannerEnabledChanged, this, [this](bool enabled) {
				if (enabled) {
					this->scan();
					this->scanTimer.start();
				} else {
					auto any = false;
					for (const auto& other: std::as_const(this->wifis)) any = any || other.device->scannerEnabled();
					if (!any) this->scanTimer.stop();
				}
			});
			NET_LUID luid {};
			if (ConvertInterfaceGuidToLuid(&info.InterfaceGuid, &luid) == NO_ERROR) {
				const auto alias = interfaceAlias(luid);
				device->bindableName().setValue(alias.isEmpty() ? QString::fromWCharArray(info.strInterfaceDescription) : alias);
				MIB_IF_ROW2 row {};
				row.InterfaceLuid = luid;
				if (GetIfEntry2(&row) == NO_ERROR) device->bindableAddress().setValue(macAddress(row.PhysicalAddress, row.PhysicalAddressLength));
			}
			it = this->wifis.insert(key, wifi);
			emit this->deviceAdded(device);
		}
		this->refreshWifiInterface(it.value());
	}

	for (auto it = this->wifis.begin(); it != this->wifis.end();) {
		if (present.contains(it.key())) {
			++it;
			continue;
		}
		auto* device = it->device;
		emit this->deviceRemoved(device);
		device->deleteLater();
		it = this->wifis.erase(it);
	}
}

WifiNetwork* WinNetworkBackend::addWifiNetwork(WifiInterface& wifi, const QByteArray& ssid) {
	auto* device = wifi.device;
	auto* network = new WifiNetwork(QString::fromUtf8(ssid), device, device);
	QObject::connect(network, &WifiNetwork::requestConnect, this, [this, device, ssid] { this->connectNetwork(device, ssid, {}); });
	QObject::connect(network, &WifiNetwork::requestConnectWithPsk, this, [this, device, ssid](const QString& psk) {
		this->connectNetwork(device, ssid, psk);
	});
	QObject::connect(network, &WifiNetwork::requestDisconnect, this, [this, device] { this->disconnectDevice(device); });
	QObject::connect(network, &WifiNetwork::requestForget, this, [this, device, ssid] { this->forgetNetwork(device, ssid); });
	wifi.networks.insert(ssid, network);
	device->networkAdded(network);
	return network;
}

void WinNetworkBackend::refreshWifiInterface(WifiInterface& wifi) {
	auto* device = wifi.device;
	auto state = ConnectionState::Disconnected;
	if (const auto current = queryInterface<WLAN_INTERFACE_STATE>(this->wlan, wifi.guid, wlan_intf_opcode_interface_state)) {
		state = interfaceState(*current);
	}
	wifi.connected.clear();
	if (state != ConnectionState::Disconnected) {
		if (const auto connection = queryInterface<WLAN_CONNECTION_ATTRIBUTES>(this->wlan, wifi.guid, wlan_intf_opcode_current_connection)) {
			wifi.connected = ssidBytes(connection->wlanAssociationAttributes.dot11Ssid);
		}
	}
	device->bindableState().setValue(state);

	struct Seen {
		qreal signal = 0;
		WifiSecurityType::Enum security = WifiSecurityType::Unknown;
		bool known = false;
	};
	QHash<QByteArray, Seen> seen;
	WLAN_AVAILABLE_NETWORK_LIST* raw = nullptr;
	if (WlanGetAvailableNetworkList(this->wlan, &wifi.guid, 0, nullptr, &raw) == ERROR_SUCCESS) {
		const WlanBuffer<WLAN_AVAILABLE_NETWORK_LIST> list(raw);
		for (DWORD i = 0; i < list->dwNumberOfItems; ++i) {
			const auto& entry = list->Network[i];
			if (entry.dot11BssType != dot11_BSS_type_infrastructure) continue;
			const auto ssid = ssidBytes(entry.dot11Ssid);
			if (ssid.isEmpty()) continue;
			auto& item = seen[ssid];
			item.signal = std::max(item.signal, entry.wlanSignalQuality / 100.0);
			item.known = item.known || (entry.dwFlags & WLAN_AVAILABLE_NETWORK_HAS_PROFILE) != 0;
			if (item.security == WifiSecurityType::Unknown) item.security = securityType(entry.dot11DefaultAuthAlgorithm, entry.bSecurityEnabled != FALSE);
		}
	}
	if (!wifi.connected.isEmpty() && !seen.contains(wifi.connected)) seen.insert(wifi.connected, Seen {.signal = 0, .security = WifiSecurityType::Unknown, .known = true});

	for (auto it = seen.cbegin(); it != seen.cend(); ++it) {
		auto* network = wifi.networks.value(it.key());
		if (network == nullptr) network = this->addWifiNetwork(wifi, it.key());
		auto networkState = ConnectionState::Disconnected;
		if (it.key() == wifi.connected) networkState = state;
		else if (it.key() == wifi.pending && state == ConnectionState::Connecting) networkState = ConnectionState::Connecting;
		network->bindableSignalStrength().setValue(it->signal);
		network->bindableSecurity().setValue(it->security);
		network->bindableKnown().setValue(it->known);
		network->bindableState().setValue(networkState);
		network->bindableConnected().setValue(networkState == ConnectionState::Connected);
	}

	for (auto it = wifi.networks.begin(); it != wifi.networks.end();) {
		if (seen.contains(it.key())) {
			++it;
			continue;
		}
		auto* network = it.value();
		device->networkRemoved(network);
		network->deleteLater();
		it = wifi.networks.erase(it);
	}
}

void WinNetworkBackend::refreshRadio() {
	if (this->wlan == nullptr) return;
	auto software = false;
	auto hardware = false;
	for (const auto& wifi: std::as_const(this->wifis)) {
		const auto radio = queryInterface<WLAN_RADIO_STATE>(this->wlan, wifi.guid, wlan_intf_opcode_radio_state);
		if (!radio) continue;
		for (DWORD i = 0; i < radio->dwNumberOfPhys; ++i) {
			software = software || radio->PhyRadioState[i].dot11SoftwareRadioState == dot11_radio_state_on;
			hardware = hardware || radio->PhyRadioState[i].dot11HardwareRadioState == dot11_radio_state_on;
		}
	}
	this->bWifiHardwareEnabled = hardware;
	this->bWifiEnabled = software && hardware;
}

void WinNetworkBackend::setWifiEnabled(bool enabled) {
	if (this->wlan == nullptr) return;
	for (const auto& wifi: std::as_const(this->wifis)) {
		const auto radio = queryInterface<WLAN_RADIO_STATE>(this->wlan, wifi.guid, wlan_intf_opcode_radio_state);
		if (!radio) continue;
		for (DWORD i = 0; i < radio->dwNumberOfPhys; ++i) {
			auto phy = radio->PhyRadioState[i];
			phy.dot11SoftwareRadioState = enabled ? dot11_radio_state_on : dot11_radio_state_off;
			phy.dot11HardwareRadioState = dot11_radio_state_unknown;
			const auto result = WlanSetInterface(this->wlan, &wifi.guid, wlan_intf_opcode_radio_state, sizeof(phy), &phy, nullptr);
			if (result != ERROR_SUCCESS) qCWarning(logWinNetwork) << "Could not switch the Wi-Fi radio:" << result;
		}
	}
	this->scheduleRefresh();
}

void WinNetworkBackend::scan() {
	if (this->wlan == nullptr) return;
	for (const auto& wifi: std::as_const(this->wifis)) {
		if (wifi.device->scannerEnabled()) WlanScan(this->wlan, &wifi.guid, nullptr, nullptr, nullptr);
	}
}

void WinNetworkBackend::connectNetwork(WifiDevice* device, const QByteArray& ssid, const QString& psk) {
	auto* wifi = this->wifiFor(device);
	if (wifi == nullptr || this->wlan == nullptr) return;
	auto* network = wifi->networks.value(ssid);

	WLAN_AVAILABLE_NETWORK entry {};
	auto found = false;
	auto hasProfile = false;
	WLAN_AVAILABLE_NETWORK_LIST* raw = nullptr;
	if (WlanGetAvailableNetworkList(this->wlan, &wifi->guid, 0, nullptr, &raw) == ERROR_SUCCESS) {
		const WlanBuffer<WLAN_AVAILABLE_NETWORK_LIST> list(raw);
		for (DWORD i = 0; i < list->dwNumberOfItems; ++i) {
			const auto& candidate = list->Network[i];
			if (ssidBytes(candidate.dot11Ssid) != ssid || candidate.dot11BssType != dot11_BSS_type_infrastructure) continue;
			const auto candidateProfile = (candidate.dwFlags & WLAN_AVAILABLE_NETWORK_HAS_PROFILE) != 0;
			if (!found || (candidateProfile && !hasProfile)) {
				entry = candidate;
				found = true;
				hasProfile = candidateProfile;
			}
		}
	}
	if (!found) {
		if (network != nullptr) emit network->connectionFailed(ConnectionFailReason::WifiNetworkLost);
		return;
	}

	QString profile = hasProfile ? QString::fromWCharArray(entry.strProfileName) : QString();
	if (!psk.isEmpty()) {
		const auto auth = entry.dot11DefaultAuthAlgorithm;
		const auto authentication = auth == DOT11_AUTH_ALGO_WPA3_SAE ? QStringLiteral("WPA3SAE")
		                          : auth == DOT11_AUTH_ALGO_WPA_PSK  ? QStringLiteral("WPAPSK")
		                                                             : QStringLiteral("WPA2PSK");
		const auto encryption = entry.dot11DefaultCipherAlgorithm == DOT11_CIPHER_ALGO_TKIP ? QStringLiteral("TKIP") : QStringLiteral("AES");
		const auto keyType = psk.size() == 64 && auth != DOT11_AUTH_ALGO_WPA3_SAE ? QStringLiteral("networkKey") : QStringLiteral("passPhrase");
		if (profile.isEmpty()) profile = QString::fromUtf8(ssid);
		const auto document = QStringLiteral(
		    "<WLANProfile xmlns=\"http://www.microsoft.com/networking/WLAN/profile/v1\"><name>%1</name>"
		    "<SSIDConfig><SSID><hex>%2</hex></SSID></SSIDConfig><connectionType>ESS</connectionType>"
		    "<connectionMode>auto</connectionMode><MSM><security><authEncryption><authentication>%3</authentication>"
		    "<encryption>%4</encryption><useOneX>false</useOneX></authEncryption><sharedKey><keyType>%5</keyType>"
		    "<protected>false</protected><keyMaterial>%6</keyMaterial></sharedKey></security></MSM></WLANProfile>"
		)
		                          .arg(xmlEscaped(profile), QString::fromLatin1(ssid.toHex().toUpper()), authentication, encryption, keyType, xmlEscaped(psk));
		DWORD reason = 0;
		const auto wide = document.toStdWString();
		const auto result = WlanSetProfile(this->wlan, &wifi->guid, 0, wide.c_str(), nullptr, TRUE, nullptr, &reason);
		if (result != ERROR_SUCCESS) {
			qCWarning(logWinNetwork) << "Could not save the Wi-Fi profile for" << QString::fromUtf8(ssid) << result << reason;
			if (network != nullptr) emit network->connectionFailed(ConnectionFailReason::NoSecrets);
			return;
		}
		hasProfile = true;
	} else if (!hasProfile && entry.bSecurityEnabled) {
		if (network != nullptr) emit network->connectionFailed(ConnectionFailReason::NoSecrets);
		return;
	}

	auto networkSsid = dot11Ssid(ssid);
	const auto profileName = profile.toStdWString();
	WLAN_CONNECTION_PARAMETERS parameters {};
	parameters.wlanConnectionMode = hasProfile ? wlan_connection_mode_profile : wlan_connection_mode_discovery_unsecure;
	parameters.strProfile = hasProfile ? profileName.c_str() : nullptr;
	parameters.pDot11Ssid = &networkSsid;
	parameters.dot11BssType = dot11_BSS_type_infrastructure;
	const auto result = WlanConnect(this->wlan, &wifi->guid, &parameters, nullptr);
	if (result != ERROR_SUCCESS) {
		qCWarning(logWinNetwork) << "Could not connect to" << QString::fromUtf8(ssid) << result;
		if (network != nullptr) emit network->connectionFailed(ConnectionFailReason::WifiClientFailed);
		return;
	}
	wifi->pending = ssid;
	if (network != nullptr) network->bindableState().setValue(ConnectionState::Connecting);
	this->scheduleRefresh();
}

void WinNetworkBackend::disconnectDevice(WifiDevice* device) {
	auto* wifi = this->wifiFor(device);
	if (wifi == nullptr || this->wlan == nullptr) return;
	wifi->pending.clear();
	WlanDisconnect(this->wlan, &wifi->guid, nullptr);
	this->scheduleRefresh();
}

void WinNetworkBackend::forgetNetwork(WifiDevice* device, const QByteArray& ssid) {
	auto* wifi = this->wifiFor(device);
	if (wifi == nullptr || this->wlan == nullptr) return;
	WLAN_PROFILE_INFO_LIST* raw = nullptr;
	if (WlanGetProfileList(this->wlan, &wifi->guid, nullptr, &raw) != ERROR_SUCCESS) return;
	const WlanBuffer<WLAN_PROFILE_INFO_LIST> profiles(raw);
	for (DWORD i = 0; i < profiles->dwNumberOfItems; ++i) {
		const auto& info = profiles->ProfileInfo[i];
		LPWSTR xml = nullptr;
		DWORD flags = 0;
		if (WlanGetProfile(this->wlan, &wifi->guid, info.strProfileName, nullptr, &xml, &flags, nullptr) != ERROR_SUCCESS) continue;
		const auto document = QString::fromWCharArray(xml);
		WlanFreeMemory(xml);
		const auto hex = QString::fromLatin1(ssid.toHex().toUpper());
		const auto name = QStringLiteral("<name>%1</name>").arg(xmlEscaped(QString::fromUtf8(ssid)));
		if (!document.contains(QStringLiteral("<hex>") + hex + QStringLiteral("</hex>"), Qt::CaseInsensitive) && !document.contains(name)) continue;
		WlanDeleteProfile(this->wlan, &wifi->guid, info.strProfileName, nullptr);
	}
	this->scheduleRefresh();
}

void WinNetworkBackend::refreshWired() {
	MIB_IF_TABLE2* table = nullptr;
	if (GetIfTable2(&table) != NO_ERROR) return;
	QSet<quint64> present;
	for (ULONG i = 0; i < table->NumEntries; ++i) {
		const auto& row = table->Table[i];
		if (row.Type != IF_TYPE_ETHERNET_CSMACD || !row.InterfaceAndOperStatusFlags.HardwareInterface
		    || row.InterfaceAndOperStatusFlags.FilterInterface)
		{
			continue;
		}
		const auto key = row.InterfaceLuid.Value;
		present.insert(key);
		auto it = this->wireds.find(key);
		if (it == this->wireds.end()) {
			WiredInterface wired;
			wired.device = new WiredDevice(this);
			wired.device->bindableAutoconnect().setValue(true);
			wired.device->bindableNmManaged().setValue(true);
			QObject::connect(wired.device, &WiredDevice::requestDisconnect, this, [] {
				qCWarning(logWinNetwork) << "Disconnecting a wired device is not supported on Windows";
			});
			it = this->wireds.insert(key, wired);
			emit this->deviceAdded(it->device);
		}
		auto& wired = it.value();
		const auto alias = QString::fromWCharArray(row.Alias);
		wired.device->bindableName().setValue(alias);
		wired.device->bindableAddress().setValue(macAddress(row.PhysicalAddress, row.PhysicalAddressLength));
		const auto link = row.MediaConnectState == MediaConnectStateConnected;
		const auto state = link && row.OperStatus == IfOperStatusUp ? ConnectionState::Connected : ConnectionState::Disconnected;
		wired.device->bindableHasLink().setValue(link);
		wired.device->bindableLinkSpeed().setValue(static_cast<quint32>(row.ReceiveLinkSpeed / 1000000));
		wired.device->bindableState().setValue(state);
		if (link && wired.network == nullptr) {
			wired.network = new Network(alias, wired.device, wired.device);
			QObject::connect(wired.network, &Network::requestDisconnect, this, [] {
				qCWarning(logWinNetwork) << "Disconnecting a wired network is not supported on Windows";
			});
			wired.device->networkAdded(wired.network);
		} else if (!link && wired.network != nullptr) {
			wired.device->networkRemoved(wired.network);
			wired.network->deleteLater();
			wired.network = nullptr;
		}
		if (wired.network != nullptr) {
			wired.network->bindableName().setValue(alias);
			wired.network->bindableKnown().setValue(true);
			wired.network->bindableState().setValue(state);
			wired.network->bindableConnected().setValue(state == ConnectionState::Connected);
		}
	}
	FreeMibTable(table);

	for (auto it = this->wireds.begin(); it != this->wireds.end();) {
		if (present.contains(it.key())) {
			++it;
			continue;
		}
		emit this->deviceRemoved(it->device);
		it->device->deleteLater();
		it = this->wireds.erase(it);
	}
}

void WinNetworkBackend::refreshConnectivity() {
	NL_NETWORK_CONNECTIVITY_HINT hint {};
	if (GetNetworkConnectivityHint(&hint) != NO_ERROR) {
		this->bConnectivity = NetworkConnectivity::Unknown;
		return;
	}
	switch (hint.ConnectivityLevel) {
	case NetworkConnectivityLevelHintNone: this->bConnectivity = NetworkConnectivity::None; break;
	case NetworkConnectivityLevelHintLocalAccess: this->bConnectivity = NetworkConnectivity::Limited; break;
	case NetworkConnectivityLevelHintInternetAccess: this->bConnectivity = NetworkConnectivity::Full; break;
	case NetworkConnectivityLevelHintConstrainedInternetAccess: this->bConnectivity = NetworkConnectivity::Portal; break;
	default: this->bConnectivity = NetworkConnectivity::Unknown; break;
	}
}

void WinNetworkBackend::checkConnectivity() { this->refreshConnectivity(); }

} // namespace qs::network
