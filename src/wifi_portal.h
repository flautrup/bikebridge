#pragma once

#include <cstdint>

namespace bikebridge::portal {

inline constexpr char kPortalApSsid[] = "BikeBridge-Setup";
inline constexpr char kPortalIpText[] = "192.168.4.1";

enum class PortalResult : uint8_t {
  kNone = 0,
  kSaved,
  kCleared,
  kCancelled,
};

// Starts SoftAP "BikeBridge-Setup" (192.168.4.1), scans nearby Wi-Fi networks, and launches
// wildcard DNSServer + WebServer (allocated only while portal is active).
bool Start();

// Processes pending DNS and HTTP requests (non-blocking; call from loop()).
void Poll();

// Stops WebServer, DNSServer, and SoftAP, freeing portal resources and restoring WIFI_STA.
void Stop();

// Returns true while the captive portal is currently active.
bool IsActive();

// Returns the completed portal result once the HTTP response flush grace window has elapsed.
PortalResult ConsumeResult();

}  // namespace bikebridge::portal
