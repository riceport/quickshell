#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <netlistmgr.h>
#include <tlhelp32.h>
#include <wlanapi.h>

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <fcntl.h>
#include <io.h>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace {

using Fields = std::vector<std::string>;

std::string utf8(std::wstring_view value) {
	if (value.empty()) return {};
	const auto length = static_cast<int>(value.size());
	const auto size = WideCharToMultiByte(CP_UTF8, 0, value.data(), length, nullptr, 0, nullptr, nullptr);
	std::string result(size, '\0');
	if (size) WideCharToMultiByte(CP_UTF8, 0, value.data(), length, result.data(), size, nullptr, nullptr);
	return result;
}

std::wstring wide(std::string_view value) {
	if (value.empty()) return {};
	const auto length = static_cast<int>(value.size());
	const auto size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), length, nullptr, 0);
	std::wstring result(size, L'\0');
	if (size) MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), length, result.data(), size);
	return result;
}

std::wstring xml(std::wstring_view value) {
	std::wstring result;
	for (auto ch: value) {
		switch (ch) {
		case L'&': result += L"&amp;"; break;
		case L'<': result += L"&lt;"; break;
		case L'>': result += L"&gt;"; break;
		case L'"': result += L"&quot;"; break;
		case L'\'': result += L"&apos;"; break;
		default: result += ch; break;
		}
	}
	return result;
}

Fields splitFields(std::string_view text) {
	Fields fields;
	for (auto comma = text.find(','); comma != text.npos; comma = text.find(',')) {
		fields.emplace_back(text.substr(0, comma));
		text.remove_prefix(comma + 1);
	}
	fields.emplace_back(text);
	return fields;
}

std::string escaped(std::string_view value) {
	std::string result;
	for (auto ch: value) {
		if (ch == '\\' || ch == ':') result += '\\';
		result += ch == '\r' || ch == '\n' ? ' ' : ch;
	}
	return result;
}

std::string macAddress(const BYTE* bytes, DWORD size) {
	std::string result;
	for (DWORD i = 0; i < size; ++i) {
		char octet[4];
		std::snprintf(octet, sizeof(octet), "%02X", static_cast<unsigned>(bytes[i]));
		if (i != 0) result += ':';
		result += octet;
	}
	return result;
}

std::string ipv4(const SOCKET_ADDRESS& address) {
	if (address.lpSockaddr == nullptr || address.lpSockaddr->sa_family != AF_INET) return {};
	const auto* ipv4 = reinterpret_cast<const sockaddr_in*>(address.lpSockaddr);
	char text[INET_ADDRSTRLEN] {};
	return InetNtopA(AF_INET, &ipv4->sin_addr, text, sizeof(text)) ? text : "";
}

struct Adapter {
	std::string name;
	std::string uuid;
	std::string type;
	std::string status;
	std::string mac;
	std::string address;
	std::string gateway;
};

std::vector<Adapter> readAdapters() {
	ULONG size = 15 * 1024;
	std::vector<std::byte> buffer(size);
	constexpr auto flags = GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST;
	auto* adapters = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data());
	auto result = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, adapters, &size);
	if (result == ERROR_BUFFER_OVERFLOW) {
		buffer.resize(size);
		adapters = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data());
		result = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, adapters, &size);
	}
	std::vector<Adapter> list;
	if (result != NO_ERROR) return list;
	for (auto* a = adapters; a; a = a->Next) {
		if (a->IfType != IF_TYPE_IEEE80211 && a->IfType != IF_TYPE_ETHERNET_CSMACD) continue;
		if (a->FriendlyName == nullptr) continue;
		Adapter adapter;
		adapter.name = utf8(a->FriendlyName);
		adapter.uuid = a->AdapterName ? a->AdapterName : "";
		if (adapter.uuid.starts_with('{') && adapter.uuid.ends_with('}')) {
			adapter.uuid = adapter.uuid.substr(1, adapter.uuid.size() - 2);
		}
		adapter.type = a->IfType == IF_TYPE_IEEE80211 ? "wifi" : "ethernet";
		adapter.status = a->OperStatus == IfOperStatusUp ? "connected"
		               : a->OperStatus == IfOperStatusDown || a->OperStatus == IfOperStatusLowerLayerDown
		                   ? "disconnected" : "unavailable";
		adapter.mac = macAddress(a->PhysicalAddress, a->PhysicalAddressLength);
		for (auto* entry = a->FirstUnicastAddress; entry; entry = entry->Next) {
			const auto address = ipv4(entry->Address);
			if (address.empty()) continue;
			adapter.address = address + "/" + std::to_string(entry->OnLinkPrefixLength);
			break;
		}
		for (auto* entry = a->FirstGatewayAddress; entry; entry = entry->Next) {
			adapter.gateway = ipv4(entry->Address);
			if (!adapter.gateway.empty()) break;
		}
		list.push_back(std::move(adapter));
	}
	return list;
}

std::string connectivity() {
	if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return "unknown";
	INetworkListManager* network = nullptr;
	auto state = NLM_CONNECTIVITY_DISCONNECTED;
	if (SUCCEEDED(CoCreateInstance(CLSID_NetworkListManager, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&network)))) {
		network->GetConnectivity(&state);
		network->Release();
	}
	CoUninitialize();
	if (state & (NLM_CONNECTIVITY_IPV4_INTERNET | NLM_CONNECTIVITY_IPV6_INTERNET)) return "full";
	return state == NLM_CONNECTIVITY_DISCONNECTED ? "none" : "limited";
}

struct WlanMemory {
	void operator()(void* data) const { WlanFreeMemory(data); }
};

template <typename T>
using WlanBuffer = std::unique_ptr<T, WlanMemory>;

std::string ssid(const DOT11_SSID& value) {
	return {reinterpret_cast<const char*>(value.ucSSID),
	        std::min<std::size_t>(value.uSSIDLength, sizeof(value.ucSSID))};
}

std::string security(DOT11_AUTH_ALGORITHM algorithm) {
	switch (algorithm) {
	case DOT11_AUTH_ALGO_80211_OPEN: return "";
	case DOT11_AUTH_ALGO_80211_SHARED_KEY: return "WEP";
	case DOT11_AUTH_ALGO_WPA: return "WPA 802.1X";
	case DOT11_AUTH_ALGO_WPA_PSK: return "WPA";
	case DOT11_AUTH_ALGO_RSNA: return "WPA2 802.1X";
	case DOT11_AUTH_ALGO_RSNA_PSK: return "WPA2";
	case DOT11_AUTH_ALGO_WPA3: return "WPA3 802.1X";
	case DOT11_AUTH_ALGO_WPA3_SAE: return "WPA3";
	case DOT11_AUTH_ALGO_OWE: return "OWE";
	default: return "Secured";
	}
}

struct AccessPoint {
	std::string name;
	std::string mac;
	std::string security;
	ULONG frequency;
	ULONG signal;
	bool active;
};

enum class WifiResult { Success, MissingNetwork, MissingPassword, Failed };

class Wifi {
public:
	Wifi() {
		DWORD version = 0;
		if (WlanOpenHandle(2, nullptr, &version, &this->handle) != ERROR_SUCCESS) return;
		WLAN_INTERFACE_INFO_LIST* list = nullptr;
		if (WlanEnumInterfaces(this->handle, nullptr, &list) == ERROR_SUCCESS) this->interfaces.reset(list);
	}

	~Wifi() {
		if (this->handle) WlanCloseHandle(this->handle, nullptr);
	}

	Wifi(const Wifi&) = delete;
	Wifi& operator=(const Wifi&) = delete;

	[[nodiscard]] bool radioEnabled() const {
		if (!this->interfaces) return false;
		for (DWORD i = 0; i < this->interfaces->dwNumberOfItems; ++i) {
			const auto& guid = this->interfaces->InterfaceInfo[i].InterfaceGuid;
			auto state = this->query<WLAN_RADIO_STATE>(guid, wlan_intf_opcode_radio_state);
			if (!state) continue;
			for (DWORD j = 0; j < state->dwNumberOfPhys; ++j) {
				const auto& phy = state->PhyRadioState[j];
				if (phy.dot11SoftwareRadioState == dot11_radio_state_on
				    && phy.dot11HardwareRadioState == dot11_radio_state_on) return true;
			}
		}
		return false;
	}

	bool setRadio(bool enabled) const {
		if (!this->interfaces) return false;
		bool changed = false;
		for (DWORD i = 0; i < this->interfaces->dwNumberOfItems; ++i) {
			const auto& guid = this->interfaces->InterfaceInfo[i].InterfaceGuid;
			auto state = this->query<WLAN_RADIO_STATE>(guid, wlan_intf_opcode_radio_state);
			if (!state) continue;
			for (DWORD j = 0; j < state->dwNumberOfPhys; ++j) {
				auto phy = state->PhyRadioState[j];
				phy.dot11SoftwareRadioState = enabled ? dot11_radio_state_on : dot11_radio_state_off;
				phy.dot11HardwareRadioState = dot11_radio_state_unknown;
				if (WlanSetInterface(this->handle, &guid, wlan_intf_opcode_radio_state, sizeof(phy), &phy, nullptr)
				    == ERROR_SUCCESS) changed = true;
			}
		}
		return changed;
	}

	void scan() const {
		if (!this->interfaces) return;
		bool started = false;
		for (DWORD i = 0; i < this->interfaces->dwNumberOfItems; ++i) {
			const auto& guid = this->interfaces->InterfaceInfo[i].InterfaceGuid;
			if (WlanScan(this->handle, &guid, nullptr, nullptr, nullptr) == ERROR_SUCCESS) started = true;
		}
		if (started) Sleep(1500);
	}

	[[nodiscard]] std::string connectedName() const {
		if (!this->interfaces) return {};
		for (DWORD i = 0; i < this->interfaces->dwNumberOfItems; ++i) {
			const auto& guid = this->interfaces->InterfaceInfo[i].InterfaceGuid;
			auto active = this->query<WLAN_CONNECTION_ATTRIBUTES>(guid, wlan_intf_opcode_current_connection);
			if (active) return ssid(active->wlanAssociationAttributes.dot11Ssid);
		}
		return {};
	}

	WifiResult connect(const std::string& name) const {
		if (!this->interfaces) return WifiResult::MissingNetwork;
		for (DWORD i = 0; i < this->interfaces->dwNumberOfItems; ++i) {
			const auto& guid = this->interfaces->InterfaceInfo[i].InterfaceGuid;
			const auto active = this->query<WLAN_CONNECTION_ATTRIBUTES>(guid, wlan_intf_opcode_current_connection);
			if (active && ssid(active->wlanAssociationAttributes.dot11Ssid) == name) return WifiResult::Success;
			WlanBuffer<WLAN_AVAILABLE_NETWORK_LIST> list = this->available(guid);
			const auto* network = findNetwork(list, name);
			if (network == nullptr) continue;
			if ((network->dwFlags & WLAN_AVAILABLE_NETWORK_HAS_PROFILE) == 0 && network->bSecurityEnabled) {
				return WifiResult::MissingPassword;
			}
			auto networkId = network->dot11Ssid;
			WLAN_CONNECTION_PARAMETERS parameters {};
			parameters.wlanConnectionMode = (network->dwFlags & WLAN_AVAILABLE_NETWORK_HAS_PROFILE)
			                                  ? wlan_connection_mode_profile : wlan_connection_mode_discovery_unsecure;
			parameters.strProfile = parameters.wlanConnectionMode == wlan_connection_mode_profile
			                          ? network->strProfileName : nullptr;
			parameters.pDot11Ssid = &networkId;
			parameters.dot11BssType = dot11_BSS_type_infrastructure;
			if (WlanConnect(this->handle, &guid, &parameters, nullptr) != ERROR_SUCCESS) return WifiResult::Failed;
			for (int retry = 0; retry < 40; ++retry) {
				auto connected = this->query<WLAN_CONNECTION_ATTRIBUTES>(guid, wlan_intf_opcode_current_connection);
				if (connected && ssid(connected->wlanAssociationAttributes.dot11Ssid) == name) return WifiResult::Success;
				Sleep(250);
			}
			return WifiResult::Failed;
		}
		return WifiResult::MissingNetwork;
	}

	bool setPassword(const std::string& name, const std::string& password) const {
		if (!this->interfaces || name.empty() || password.empty()) return false;
		const auto profileName = wide(name);
		const auto passphrase = wide(password);
		if (profileName.empty() || passphrase.empty()) return false;
		for (DWORD i = 0; i < this->interfaces->dwNumberOfItems; ++i) {
			const auto& guid = this->interfaces->InterfaceInfo[i].InterfaceGuid;
			const auto list = this->available(guid);
			const auto* network = findNetwork(list, name);
			if (network == nullptr) continue;
			const auto auth = network->dot11DefaultAuthAlgorithm;
			if (auth != DOT11_AUTH_ALGO_RSNA_PSK && auth != DOT11_AUTH_ALGO_WPA3_SAE && auth != DOT11_AUTH_ALGO_WPA_PSK) return false;
			const std::wstring authentication = auth == DOT11_AUTH_ALGO_WPA3_SAE ? L"WPA3SAE"
			                                   : auth == DOT11_AUTH_ALGO_WPA_PSK ? L"WPAPSK" : L"WPA2PSK";
			const std::wstring encryption = network->dot11DefaultCipherAlgorithm == DOT11_CIPHER_ALGO_TKIP ? L"TKIP" : L"AES";
			const std::wstring keyType = password.size() == 64 && auth != DOT11_AUTH_ALGO_WPA3_SAE ? L"networkKey" : L"passPhrase";
			const auto profile = (network->dwFlags & WLAN_AVAILABLE_NETWORK_HAS_PROFILE) != 0
			                       ? xml(network->strProfileName) : xml(profileName);
			const auto document =
			    L"<WLANProfile xmlns=\"http://www.microsoft.com/networking/WLAN/profile/v1\"><name>" + profile
			    + L"</name><SSIDConfig><SSID><name>" + xml(profileName)
			    + L"</name></SSID></SSIDConfig><connectionType>ESS</connectionType><connectionMode>manual</connectionMode>"
			      L"<MSM><security><authEncryption><authentication>" + authentication + L"</authentication><encryption>"
			    + encryption + L"</encryption><useOneX>false</useOneX></authEncryption><sharedKey><keyType>" + keyType
			    + L"</keyType><protected>false</protected><keyMaterial>" + xml(passphrase)
			    + L"</keyMaterial></sharedKey></security></MSM></WLANProfile>";
			DWORD reason = 0;
			const auto result = WlanSetProfile(this->handle, &guid, WLAN_PROFILE_USER, document.c_str(),
			                                   nullptr, TRUE, nullptr, &reason);
			return result == ERROR_SUCCESS;
		}
		return false;
	}

	bool disconnect(const std::string& name) const {
		if (!this->interfaces) return false;
		for (DWORD i = 0; i < this->interfaces->dwNumberOfItems; ++i) {
			const auto& guid = this->interfaces->InterfaceInfo[i].InterfaceGuid;
			auto active = this->query<WLAN_CONNECTION_ATTRIBUTES>(guid, wlan_intf_opcode_current_connection);
			if (!active || ssid(active->wlanAssociationAttributes.dot11Ssid) != name) continue;
			return WlanDisconnect(this->handle, &guid, nullptr) == ERROR_SUCCESS;
		}
		return false;
	}

	[[nodiscard]] std::vector<AccessPoint> networks() const {
		std::vector<AccessPoint> list;
		if (!this->interfaces) return list;
		for (DWORD i = 0; i < this->interfaces->dwNumberOfItems; ++i) {
			const auto& guid = this->interfaces->InterfaceInfo[i].InterfaceGuid;
			auto active = this->query<WLAN_CONNECTION_ATTRIBUTES>(guid, wlan_intf_opcode_current_connection);
			const auto name = active ? ssid(active->wlanAssociationAttributes.dot11Ssid) : "";
			const auto activeMac = active ? macAddress(active->wlanAssociationAttributes.dot11Bssid, 6) : "";
			const auto known = this->available(guid);
			WLAN_BSS_LIST* raw = nullptr;
			if (WlanGetNetworkBssList(this->handle, &guid, nullptr, dot11_BSS_type_any, FALSE, nullptr, &raw)
			    == ERROR_SUCCESS) {
				WlanBuffer<WLAN_BSS_LIST> entries(raw);
				for (DWORD j = 0; j < entries->dwNumberOfItems; ++j) {
					const auto& entry = entries->wlanBssEntries[j];
					auto networkName = ssid(entry.dot11Ssid);
					if (networkName.empty()) continue;
					auto mac = macAddress(entry.dot11Bssid, 6);
					auto encryption = (entry.usCapabilityInformation & 0x10) ? std::string("Secured") : std::string();
					if (known) {
						for (DWORD k = 0; k < known->dwNumberOfItems; ++k) {
							const auto& row = known->Network[k];
							if (networkName != ssid(row.dot11Ssid) || row.bSecurityEnabled != !encryption.empty()) continue;
							encryption = security(row.dot11DefaultAuthAlgorithm);
							break;
						}
					}
					const bool connected = mac == activeMac && networkName == name;
					list.push_back({std::move(networkName), std::move(mac), std::move(encryption),
					                entry.ulChCenterFrequency / 1000, entry.uLinkQuality, connected});
				}
			}
			if (active && std::none_of(list.begin(), list.end(), [&](const auto& ap) { return ap.mac == activeMac; })) {
				list.push_back({name, activeMac, security(active->wlanSecurityAttributes.dot11AuthAlgorithm),
				                0, active->wlanAssociationAttributes.wlanSignalQuality, true});
			}
			if (known) {
				for (DWORD j = 0; j < known->dwNumberOfItems; ++j) {
					const auto& row = known->Network[j];
					auto networkName = ssid(row.dot11Ssid);
					if (networkName.empty() || std::any_of(list.begin(), list.end(), [&](const auto& ap) {
						return ap.name == networkName;
					})) continue;
					list.push_back({std::move(networkName), {}, security(row.dot11DefaultAuthAlgorithm),
					                0, row.wlanSignalQuality, (row.dwFlags & WLAN_AVAILABLE_NETWORK_CONNECTED) != 0});
				}
			}
		}
		std::stable_sort(list.begin(), list.end(), [](const auto& a, const auto& b) {
			return a.active != b.active ? a.active > b.active : a.signal > b.signal;
		});
		return list;
	}

private:
	[[nodiscard]] WlanBuffer<WLAN_AVAILABLE_NETWORK_LIST> available(const GUID& guid) const {
		WLAN_AVAILABLE_NETWORK_LIST* result = nullptr;
		WlanGetAvailableNetworkList(this->handle, &guid, 0, nullptr, &result);
		return WlanBuffer<WLAN_AVAILABLE_NETWORK_LIST>(result);
	}

	[[nodiscard]] static const WLAN_AVAILABLE_NETWORK* findNetwork(
	    const WlanBuffer<WLAN_AVAILABLE_NETWORK_LIST>& list,
	    const std::string& name
	) {
		if (!list) return nullptr;
		for (DWORD i = 0; i < list->dwNumberOfItems; ++i) {
			const auto& row = list->Network[i];
			if (ssid(row.dot11Ssid) == name) return &row;
		}
		return nullptr;
	}

	template <typename T>
	[[nodiscard]] WlanBuffer<T> query(const GUID& guid, WLAN_INTF_OPCODE opcode) const {
		DWORD bytes = 0;
		void* result = nullptr;
		if (WlanQueryInterface(this->handle, &guid, opcode, nullptr, &bytes, &result, nullptr) != ERROR_SUCCESS) return {};
		return WlanBuffer<T>(static_cast<T*>(result));
	}

	HANDLE handle = nullptr;
	WlanBuffer<WLAN_INTERFACE_INFO_LIST> interfaces;
};

int fail(const char* message) {
	std::fprintf(stderr, "nmcli: %s\n", message);
	return 1;
}

void line(const Fields& values, bool terse) {
	for (size_t i = 0; i < values.size(); ++i) {
		if (i) std::fputs(terse ? ":" : "  ", stdout);
		std::fputs((terse ? escaped(values[i]) : values[i]).c_str(), stdout);
	}
	std::fputc('\n', stdout);
}

template <typename Lookup>
void row(const Fields& fields, bool terse, Lookup lookup) {
	Fields values;
	for (const auto& field: fields) values.push_back(lookup(field));
	line(values, terse);
}

std::string monitorSnapshot() {
	Wifi wifi;
	std::string current = connectivity() + ":" + wifi.connectedName() + (wifi.radioEnabled() ? ":on" : ":off");
	for (const auto& adapter: readAdapters()) {
		current += "\n" + adapter.name + ":" + adapter.status + ":" + adapter.address + ":" + adapter.gateway;
	}
	return current;
}

HANDLE openParentProcess() {
	const auto snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
	if (snapshot == INVALID_HANDLE_VALUE) return nullptr;
	DWORD parent = 0;
	PROCESSENTRY32W entry {};
	entry.dwSize = sizeof(entry);
	if (Process32FirstW(snapshot, &entry)) {
		do {
			if (entry.th32ProcessID != GetCurrentProcessId()) continue;
			parent = entry.th32ParentProcessID;
			break;
		} while (Process32NextW(snapshot, &entry));
	}
	CloseHandle(snapshot);
	return parent == 0 ? nullptr : OpenProcess(SYNCHRONIZE, FALSE, parent);
}

int monitor() {
	const std::unique_ptr<void, decltype(&CloseHandle)> parent(openParentProcess(), &CloseHandle);
	if (!parent) return fail("could not track the calling process");
	auto previous = monitorSnapshot();
	for (;;) {
		if (WaitForSingleObject(parent.get(), 2000) != WAIT_TIMEOUT) return 0;
		auto current = monitorSnapshot();
		if (current == previous) continue;
		previous = std::move(current);
		std::puts("Network connectivity changed");
		if (std::fflush(stdout) != 0) return 1;
	}
}

}

int wmain(int argc, wchar_t** argv) {
	_setmode(_fileno(stdout), _O_BINARY);
	bool terse = false;
	Fields fields;
	Fields command;
	for (int i = 1; i < argc; ++i) {
		const auto arg = utf8(argv[i]);
		if (arg == "-t" || arg == "--terse") terse = true;
		else if (arg == "-f" || arg == "--fields" || arg == "-g" || arg == "--get-values") {
			if (++i == argc) return fail("missing fields");
			fields = splitFields(utf8(argv[i]));
			if (arg == "-g" || arg == "--get-values") terse = true;
		} else command.push_back(arg);
	}
	if (command.empty() || command.front() == "--help") {
		std::puts("Usage: nmcli [-t] [-f FIELDS | -g FIELDS] { general | device | connection | radio | monitor }");
		return command.empty() ? 1 : 0;
	}
	const auto& object = command.front();
	const auto operation = command.size() > 1 ? command[1] : "";
	if (object == "monitor") return monitor();
	if (object == "general" || object == "g") {
		std::puts(connectivity().c_str());
		return 0;
	}
	if (object == "radio" && operation == "wifi") {
		Wifi wifi;
		if (command.size() == 2) {
			std::puts(wifi.radioEnabled() ? "enabled" : "disabled");
			return 0;
		}
		if (command.size() != 3 || (command[2] != "on" && command[2] != "off")) return fail("expected on or off");
		return wifi.setRadio(command[2] == "on") ? 0 : fail("could not change the Wi-Fi radio state");
	}
	if (object == "device" || object == "dev" || object == "d") {
		if ((operation == "wifi" || operation == "w") && command.size() == 4 && command[2] == "connect") {
			switch (Wifi().connect(command[3])) {
			case WifiResult::Success:
				std::puts("Wi-Fi connection activated");
				return 0;
			case WifiResult::MissingNetwork: return fail("Wi-Fi network was not found");
			case WifiResult::MissingPassword: return fail("Secrets were required, but not provided");
			case WifiResult::Failed: return fail("Wi-Fi connection failed");
			}
		}
		if (operation == "status" || operation == "s" || operation.empty()) {
			if (fields.empty()) fields = {"DEVICE", "TYPE", "STATE"};
			if (!terse) line(fields, false);
			const auto radio = Wifi().radioEnabled();
			for (const auto& dev: readAdapters()) {
				row(fields, terse, [&](const auto& field) -> std::string {
					if (field == "DEVICE") return dev.name;
					if (field == "TYPE") return dev.type;
					if (field == "STATE") return dev.type == "wifi" && !radio && dev.status != "connected"
					                               ? "unavailable" : dev.status;
					return {};
				});
			}
			return 0;
		}
		if (operation == "show" && command.size() == 3) {
			for (const auto& dev: readAdapters()) {
				if (dev.name != command[2]) continue;
				std::printf("GENERAL.DEVICE:%s\nGENERAL.HWADDR:%s\nIP4.ADDRESS[1]:%s\nIP4.GATEWAY:%s\n",
				            dev.name.c_str(), dev.mac.c_str(), dev.address.c_str(), dev.gateway.c_str());
				return 0;
			}
			return fail("device not found");
		}
		if ((operation == "wifi" || operation == "w")
		    && (command.size() == 2 || command[2] == "list" || command[2] == "l")) {
			Wifi wifi;
			if (command.size() == 5 && command[3] == "--rescan" && command[4] == "yes") wifi.scan();
			if (fields.empty()) fields = {"IN-USE", "BSSID", "SSID", "FREQ", "SIGNAL", "SECURITY"};
			if (!terse) line(fields, false);
			for (const auto& ap: wifi.networks()) {
				row(fields, terse, [&](const auto& field) -> std::string {
					if (field == "ACTIVE") return ap.active ? "yes" : "no";
					if (field == "IN-USE") return ap.active ? "*" : " ";
					if (field == "SIGNAL") return std::to_string(ap.signal);
					if (field == "FREQ") return std::to_string(ap.frequency);
					if (field == "SSID") return ap.name;
					if (field == "BSSID") return ap.mac;
					if (field == "SECURITY") return ap.security;
					return {};
				});
			}
			return 0;
		}
	}
	if ((object == "connection" || object == "c") && operation == "modify"
	    && command.size() == 5 && command[3] == "wifi-sec.psk") {
		return Wifi().setPassword(command[2], command[4]) ? 0 : fail("could not save the Wi-Fi password");
	}
	if ((object == "connection" || object == "c") && operation == "down" && command.size() == 3) {
		if (!Wifi().disconnect(command[2])) return fail("Wi-Fi connection was not active");
		std::puts("Wi-Fi connection deactivated");
		return 0;
	}
	if ((object == "connection" || object == "c") && operation == "show") {
		if (fields.empty()) fields = {"NAME", "UUID", "TYPE"};
		if (!terse) line(fields, false);
		const auto wifiName = Wifi().connectedName();
		for (const auto& dev: readAdapters()) {
			if (dev.status != "connected") continue;
			row(fields, terse, [&](const auto& field) -> std::string {
				if (field == "NAME") return dev.type == "wifi" && !wifiName.empty() ? wifiName : dev.name;
				if (field == "UUID") return dev.uuid;
				if (field == "TYPE") return dev.type == "wifi" ? "802-11-wireless" : "802-3-ethernet";
				return {};
			});
		}
		return 0;
	}
	return fail("command is not supported");
}
