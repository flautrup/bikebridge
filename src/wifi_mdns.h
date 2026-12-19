#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "bridge_core/wifi_config.h"

namespace bikebridge::net {

inline constexpr char kMdnsHostname[] = "bikebridge";
inline constexpr char kMdnsInstanceName[] = "BikeBridge";

// Loads saved Wi-Fi credentials from NVS ("bb_wifi"). Returns true if an SSID is saved.
bool LoadWifiCredentials(core::WifiCredentials& out);

// Validates and persists Wi-Fi credentials to NVS ("bb_wifi") without logging the password.
bool SaveWifiCredentials(const core::WifiCredentials& creds);

// Removes saved Wi-Fi credentials from NVS ("bb_wifi").
bool ClearWifiCredentials();

// Starts non-blocking STA Wi-Fi connection using the provided credentials.
void InitWifi(const char* ssid, const char* password);

// Stops STA reconnect supervision and disconnects STA (e.g. before entering Captive Portal).
void DisconnectWifi();

// Supervises Wi-Fi state and initiates periodic reconnects if disconnected.
void PollWifi();

// Returns true when STA Wi-Fi is connected with an IP address.
bool IsWifiConnected();

// Returns the currently configured STA SSID (empty if unconfigured).
const char* ActiveWifiSsid();

// Starts mDNS and advertises `_wahoo-fitness-tnp._tcp` on tcp_port with DIRCON TXT records.
bool StartMdns(const char* ble_service_uuids, const char* serial_number, uint16_t tcp_port);

// Updates `ble-service-uuids` TXT and re-announces mDNS if the list changed.
bool UpdateMdnsServiceUuids(const char* ble_service_uuids);

// Stops mDNS responder.
void StopMdns();

// Returns true when mDNS advertisement is active.
bool IsMdnsRunning();

// Formats the local IPv4 address (e.g. "192.168.1.42") into out.
bool LocalIpString(char* out, std::size_t out_cap);

// Reads the 6-byte STA MAC address into out.
bool StaMacBytes(std::array<uint8_t, 6>& out);

}  // namespace bikebridge::net
