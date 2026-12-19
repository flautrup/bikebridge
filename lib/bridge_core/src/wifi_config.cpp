#include "bridge_core/wifi_config.h"

#include <cstring>

namespace bikebridge::core {
namespace {

int HexDigitValue(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
  if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
  return -1;
}

}  // namespace

bool ValidateWifiCredentials(const char* ssid, const char* password) {
  if (ssid == nullptr) {
    return false;
  }
  const std::size_t ssid_len = std::strlen(ssid);
  if (ssid_len == 0 || ssid_len > WifiCredentials::kMaxSsidLen) {
    return false;
  }
  for (std::size_t i = 0; i < ssid_len; ++i) {
    const unsigned char ch = static_cast<unsigned char>(ssid[i]);
    if (ch < 0x20U || ch == 0x7FU) {
      return false;
    }
  }

  if (password == nullptr || password[0] == '\0') {
    return true;  // Open Wi-Fi network
  }
  const std::size_t pass_len = std::strlen(password);
  if (pass_len < 8 || pass_len > WifiCredentials::kMaxPasswordLen) {
    return false;
  }
  for (std::size_t i = 0; i < pass_len; ++i) {
    const unsigned char ch = static_cast<unsigned char>(password[i]);
    if (ch < 0x20U || ch == 0x7FU) {
      return false;
    }
  }
  return true;
}

bool UrlDecodeFormValue(const char* src, char* dst, std::size_t dst_cap) {
  if (dst == nullptr || dst_cap == 0) {
    return false;
  }
  dst[0] = '\0';
  if (src == nullptr) {
    return true;
  }

  std::size_t out = 0;
  for (std::size_t i = 0; src[i] != '\0'; ++i) {
    char decoded = src[i];
    if (decoded == '+') {
      decoded = ' ';
    } else if (decoded == '%') {
      const int hi = HexDigitValue(src[i + 1]);
      if (hi < 0) {
        dst[0] = '\0';
        return false;
      }
      const int lo = HexDigitValue(src[i + 2]);
      if (lo < 0) {
        dst[0] = '\0';
        return false;
      }
      decoded = static_cast<char>((hi << 4) | lo);
      i += 2;
    }

    if (out + 1 >= dst_cap) {
      dst[0] = '\0';
      return false;
    }
    dst[out++] = decoded;
  }

  dst[out] = '\0';
  return true;
}

std::size_t HtmlEscape(const char* src, char* dst, std::size_t dst_cap) {
  if (dst == nullptr || dst_cap == 0) {
    return 0;
  }
  dst[0] = '\0';
  if (src == nullptr) {
    return 0;
  }

  std::size_t out = 0;
  for (std::size_t i = 0; src[i] != '\0'; ++i) {
    const char* rep = nullptr;
    switch (src[i]) {
      case '&':
        rep = "&amp;";
        break;
      case '<':
        rep = "&lt;";
        break;
      case '>':
        rep = "&gt;";
        break;
      case '"':
        rep = "&quot;";
        break;
      case '\'':
        rep = "&#39;";
        break;
      default:
        break;
    }

    if (rep != nullptr) {
      const std::size_t rep_len = std::strlen(rep);
      if (out + rep_len >= dst_cap) {
        break;
      }
      std::memcpy(dst + out, rep, rep_len);
      out += rep_len;
    } else {
      if (out + 1 >= dst_cap) {
        break;
      }
      dst[out++] = src[i];
    }
  }
  dst[out] = '\0';
  return out;
}

WifiProvisioningPolicy::WifiProvisioningPolicy(uint32_t boot_timeout_ms, uint32_t portal_retry_ms)
    : boot_timeout_ms_(boot_timeout_ms), portal_retry_ms_(portal_retry_ms) {}

void WifiProvisioningPolicy::Init(uint32_t now_ms, bool has_saved_credentials) {
  has_saved_credentials_ = has_saved_credentials;
  has_ever_connected_ = false;
  portal_entered_manually_ = false;
  boot_start_ms_ = now_ms;
  portal_start_ms_ = now_ms;
  mode_ = has_saved_credentials ? Mode::kBootConnecting : Mode::kPortalActive;
}

bool WifiProvisioningPolicy::RequestPortal(uint32_t now_ms, bool dircon_client_connected) {
  if (dircon_client_connected) {
    return false;
  }
  mode_ = Mode::kPortalActive;
  portal_entered_manually_ = true;
  portal_start_ms_ = now_ms;
  return true;
}

bool WifiProvisioningPolicy::ExitPortal(uint32_t now_ms) {
  if (mode_ != Mode::kPortalActive || !has_saved_credentials_) {
    return false;
  }
  mode_ = Mode::kBootConnecting;
  portal_entered_manually_ = false;
  boot_start_ms_ = now_ms;
  return true;
}

WifiProvisioningPolicy::Mode WifiProvisioningPolicy::Evaluate(uint32_t now_ms,
                                                              bool wifi_connected) {
  if (mode_ == Mode::kPortalActive) {
    if (!portal_entered_manually_ && has_saved_credentials_ && portal_retry_ms_ > 0 &&
        (now_ms - portal_start_ms_ >= portal_retry_ms_)) {
      mode_ = Mode::kBootConnecting;
      boot_start_ms_ = now_ms;
    }
    return mode_;
  }

  if (wifi_connected) {
    has_ever_connected_ = true;
    mode_ = Mode::kConnected;
    return mode_;
  }

  if (has_ever_connected_) {
    // Ride-safe: once Wi-Fi worked this session, never hijack into AP on a brief drop.
    mode_ = Mode::kBootConnecting;
    return mode_;
  }

  if (boot_timeout_ms_ > 0 && (now_ms - boot_start_ms_ >= boot_timeout_ms_)) {
    mode_ = Mode::kPortalActive;
    portal_entered_manually_ = false;
    portal_start_ms_ = now_ms;
  }
  return mode_;
}

}  // namespace bikebridge::core
