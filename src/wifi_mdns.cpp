#include "wifi_mdns.h"

#include <Arduino.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <WiFi.h>
#include <esp_wifi.h>

#include <cstdio>
#include <cstring>

#include "dircon/mdns_format.h"
#include "dircon/protocol.h"

namespace bikebridge::net {
namespace {

constexpr uint32_t kReconnectIntervalMs = 10000;
constexpr char kNvsWifiNamespace[] = "bb_wifi";
constexpr char kNvsKeySsid[] = "ssid";
constexpr char kNvsKeyPass[] = "pass";

bool g_wifi_configured = false;
bool g_mdns_running = false;
uint32_t g_last_reconnect_attempt_ms = 0;
char g_active_ssid[core::WifiCredentials::kMaxSsidLen + 1] = "";
char g_last_mdns_uuids[192] = "";
char g_last_serial[32] = "BB-0001";
uint16_t g_last_tcp_port = dircon::kDefaultTcpPort;

}  // namespace

bool LoadWifiCredentials(core::WifiCredentials& out) {
  out = core::WifiCredentials{};
  Preferences prefs;
  if (!prefs.begin(kNvsWifiNamespace, true)) {
    return false;
  }
  prefs.getString(kNvsKeySsid, out.ssid, sizeof(out.ssid));
  prefs.getString(kNvsKeyPass, out.password, sizeof(out.password));
  prefs.end();
  return !out.IsEmpty();
}

bool SaveWifiCredentials(const core::WifiCredentials& creds) {
  if (!core::ValidateWifiCredentials(creds.ssid, creds.password)) {
    return false;
  }
  Preferences prefs;
  if (!prefs.begin(kNvsWifiNamespace, false)) {
    return false;
  }
  prefs.putString(kNvsKeySsid, creds.ssid);
  prefs.putString(kNvsKeyPass, creds.password);
  prefs.end();
  Serial.printf("[net] Saved Wi-Fi SSID '%s' to NVS\n", creds.ssid);
  return true;
}

bool ClearWifiCredentials() {
  Preferences prefs;
  if (!prefs.begin(kNvsWifiNamespace, false)) {
    return false;
  }
  prefs.clear();
  prefs.end();
  g_active_ssid[0] = '\0';
  Serial.println("[net] Cleared saved Wi-Fi credentials from NVS");
  return true;
}

void InitWifi(const char* ssid, const char* password) {
  if (ssid == nullptr || ssid[0] == '\0') {
    g_wifi_configured = false;
    g_active_ssid[0] = '\0';
    Serial.println("[net] No Wi-Fi SSID configured");
    return;
  }

  g_wifi_configured = true;
  std::snprintf(g_active_ssid, sizeof(g_active_ssid), "%s", ssid);
  WiFi.mode(WIFI_STA);
  WiFi.setHostname(kMdnsHostname);
  WiFi.setAutoReconnect(true);
  // Modem sleep (WIFI_PS_MIN_MODEM) is required on ESP32-C3 for Wi-Fi + NimBLE coexistence.
  WiFi.setSleep(true);
  WiFi.begin(ssid, password != nullptr ? password : "");
  g_last_reconnect_attempt_ms = millis();
  Serial.printf("[net] Connecting to Wi-Fi SSID '%s'...\n", ssid);
}

void DisconnectWifi() {
  g_wifi_configured = false;
  StopMdns();
  WiFi.disconnect(false);
}

void PollWifi() {
  if (!g_wifi_configured) {
    return;
  }
  if (WiFi.status() == WL_CONNECTED) {
    return;
  }
  const uint32_t now = millis();
  if (now - g_last_reconnect_attempt_ms >= kReconnectIntervalMs) {
    g_last_reconnect_attempt_ms = now;
    Serial.println("[net] Wi-Fi disconnected; retrying reconnect...");
    WiFi.reconnect();
  }
}

bool IsWifiConnected() { return WiFi.status() == WL_CONNECTED; }

const char* ActiveWifiSsid() { return g_active_ssid; }

bool StartMdns(const char* ble_service_uuids, const char* serial_number, uint16_t tcp_port) {
  if (!IsWifiConnected()) {
    return false;
  }
  if (g_mdns_running) {
    return true;
  }

  if (!MDNS.begin(kMdnsHostname)) {
    Serial.println("[mdns] Failed to start MDNS responder");
    return false;
  }
  MDNS.setInstanceName(kMdnsInstanceName);

  if (!MDNS.addService(dircon::kMdnsServiceType, dircon::kMdnsProtocol, tcp_port)) {
    Serial.println("[mdns] Failed to add DIRCON service");
    MDNS.end();
    return false;
  }

  std::array<uint8_t, 6> mac{};
  char mac_str[dircon::kMacAddressStringCap] = "00-00-00-00-00-00";
  if (StaMacBytes(mac)) {
    dircon::FormatMacAddress(mac, mac_str, sizeof(mac_str));
  }

  const char* uuids_txt = ble_service_uuids != nullptr ? ble_service_uuids : "";
  const char* serial_txt = serial_number != nullptr ? serial_number : "BB-0001";

  MDNS.addServiceTxt(dircon::kMdnsServiceType, dircon::kMdnsProtocol, "ble-service-uuids",
                     uuids_txt);
  MDNS.addServiceTxt(dircon::kMdnsServiceType, dircon::kMdnsProtocol, "mac-address", mac_str);
  MDNS.addServiceTxt(dircon::kMdnsServiceType, dircon::kMdnsProtocol, "serial-number", serial_txt);

  std::snprintf(g_last_mdns_uuids, sizeof(g_last_mdns_uuids), "%s", uuids_txt);
  std::snprintf(g_last_serial, sizeof(g_last_serial), "%s", serial_txt);
  g_last_tcp_port = tcp_port;
  g_mdns_running = true;
  Serial.printf("[mdns] Advertising '%s' (%s.%s:%u) uuids='%s' mac='%s' sn='%s'\n",
                kMdnsInstanceName, dircon::kMdnsServiceType, dircon::kMdnsProtocol, tcp_port,
                uuids_txt, mac_str, serial_txt);
  return true;
}

bool UpdateMdnsServiceUuids(const char* ble_service_uuids) {
  if (!g_mdns_running || !IsWifiConnected()) {
    return false;
  }
  const char* uuids_txt = ble_service_uuids != nullptr ? ble_service_uuids : "";
  if (std::strcmp(g_last_mdns_uuids, uuids_txt) == 0) {
    return true;
  }
  char next_uuids[sizeof(g_last_mdns_uuids)];
  std::snprintf(next_uuids, sizeof(next_uuids), "%s", uuids_txt);
  StopMdns();
  return StartMdns(next_uuids, g_last_serial, g_last_tcp_port);
}

void StopMdns() {
  if (g_mdns_running) {
    MDNS.end();
    g_mdns_running = false;
    Serial.println("[mdns] Stopped");
  }
}

bool IsMdnsRunning() { return g_mdns_running; }

bool LocalIpString(char* out, std::size_t out_cap) {
  if (out == nullptr || out_cap == 0) {
    return false;
  }
  if (!IsWifiConnected()) {
    out[0] = '\0';
    return false;
  }
  const IPAddress ip = WiFi.localIP();
  const int written =
      std::snprintf(out, out_cap, "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
  return written > 0 && static_cast<std::size_t>(written) < out_cap;
}

bool StaMacBytes(std::array<uint8_t, 6>& out) {
  return esp_wifi_get_mac(WIFI_IF_STA, out.data()) == ESP_OK;
}

}  // namespace bikebridge::net
