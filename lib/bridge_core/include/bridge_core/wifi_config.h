#pragma once

#include <cstddef>
#include <cstdint>

namespace bikebridge::core {

struct WifiCredentials {
  static constexpr std::size_t kMaxSsidLen = 32;
  static constexpr std::size_t kMaxPasswordLen = 63;

  char ssid[kMaxSsidLen + 1] = "";
  char password[kMaxPasswordLen + 1] = "";

  bool IsEmpty() const { return ssid[0] == '\0'; }
};

// Validates Wi-Fi SSID (1..32 non-control bytes) and password (empty for open Wi-Fi, or 8..63 bytes).
bool ValidateWifiCredentials(const char* ssid, const char* password);

// Decodes an application/x-www-form-urlencoded value ('+' -> space, %XX hex).
// Returns false on malformed % escape or destination buffer overflow.
bool UrlDecodeFormValue(const char* src, char* dst, std::size_t dst_cap);

// Escapes HTML special characters (&, <, >, ", ') for safe rendering of scanned SSIDs.
// Returns the number of characters written (excluding NUL terminator).
std::size_t HtmlEscape(const char* src, char* dst, std::size_t dst_cap);

// Pure-C++ state machine governing NVS STA connect, boot fallback portal, and ride-safe reconnects.
class WifiProvisioningPolicy {
 public:
  enum class Mode : uint8_t {
    kBootConnecting = 0,
    kConnected = 1,
    kPortalActive = 2,
  };

  static constexpr uint32_t kDefaultBootTimeoutMs = 20000;   // 20 s boot fallback to portal
  static constexpr uint32_t kDefaultPortalRetryMs = 180000;  // 3 min retry STA if router rebooted

  explicit WifiProvisioningPolicy(uint32_t boot_timeout_ms = kDefaultBootTimeoutMs,
                                  uint32_t portal_retry_ms = kDefaultPortalRetryMs);

  void Init(uint32_t now_ms, bool has_saved_credentials);

  // Manually enters captive portal mode. Refuses (returns false) while a DIRCON client is riding.
  bool RequestPortal(uint32_t now_ms, bool dircon_client_connected);

  // Exits portal mode back to STA connecting if saved credentials exist.
  bool ExitPortal(uint32_t now_ms);

  // Evaluates transitions given current Wi-Fi STA link status.
  Mode Evaluate(uint32_t now_ms, bool wifi_connected);

  Mode CurrentMode() const { return mode_; }
  bool IsPortalActive() const { return mode_ == Mode::kPortalActive; }
  bool HasSavedCredentials() const { return has_saved_credentials_; }

 private:
  uint32_t boot_timeout_ms_;
  uint32_t portal_retry_ms_;
  Mode mode_ = Mode::kPortalActive;
  bool has_saved_credentials_ = false;
  bool has_ever_connected_ = false;
  bool portal_entered_manually_ = false;
  uint32_t boot_start_ms_ = 0;
  uint32_t portal_start_ms_ = 0;
};

}  // namespace bikebridge::core
