#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace bikebridge::net {

inline constexpr char kMdnsHostname[] = "bikebridge";
inline constexpr char kMdnsInstanceName[] = "BikeBridge";

// Starts non-blocking STA Wi-Fi connection using the provided credentials.
void InitWifi(const char* ssid, const char* password);

// Supervises Wi-Fi state and initiates periodic reconnects if disconnected.
void PollWifi();

// Returns true when STA Wi-Fi is connected with an IP address.
bool IsWifiConnected();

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
