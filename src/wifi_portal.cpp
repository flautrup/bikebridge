#include "wifi_portal.h"

#include <Arduino.h>
#include <DNSServer.h>
#include <WebServer.h>
#include <WiFi.h>

#include <array>
#include <cstdio>
#include <cstring>

#include "bridge_core/wifi_config.h"
#include "wifi_mdns.h"

namespace bikebridge::portal {
namespace {

constexpr uint16_t kDnsPort = 53;
constexpr uint16_t kHttpPort = 80;
constexpr uint32_t kResponseFlushGraceMs = 700;
constexpr std::size_t kMaxScannedNetworks = 12;

struct ScannedNetwork {
  char ssid[core::WifiCredentials::kMaxSsidLen + 1] = "";
  int8_t rssi = -127;
  bool encrypted = true;
};

DNSServer* g_dns = nullptr;
WebServer* g_web = nullptr;
bool g_active = false;
PortalResult g_result = PortalResult::kNone;
uint32_t g_result_ms = 0;

std::array<ScannedNetwork, kMaxScannedNetworks> g_scanned{};
std::size_t g_scanned_count = 0;

const char kHtmlHead[] PROGMEM =
    "<!DOCTYPE html><html><head><meta charset='utf-8'>"
    "<meta name='viewport' content='width=device-width,initial-scale=1'>"
    "<title>BikeBridge Wi-Fi Setup</title><style>"
    "body{margin:0;padding:18px;font-family:-apple-system,sans-serif;background:#0d0d0d;color:#eee;}"
    ".card{max-width:420px;margin:0 auto;background:#181c20;border:1px solid #2b323a;"
    "border-radius:14px;padding:18px;}"
    "h1{margin:0 0 6px;font-size:20px;color:#4fc3f7;}"
    "p{margin:0 0 14px;font-size:13px;color:#90a4ae;}"
    "label{display:block;font-size:13px;color:#b0bec5;margin:10px 0 4px;}"
    "input[type=text],input[type=password]{width:100%;box-sizing:border-box;padding:10px;"
    "border-radius:8px;border:1px solid #37474f;background:#0d1115;color:#fff;font-size:15px;}"
    ".nets{max-height:210px;overflow-y:auto;margin:10px 0;border:1px solid #263038;border-radius:8px;}"
    ".net{display:flex;justify-content:space-between;padding:9px 11px;border-bottom:1px solid #202830;"
    "cursor:pointer;font-size:14px;}.net:last-child{border-bottom:none;}.net:hover{background:#222c34;}"
    ".rssi{color:#90a4ae;font-size:12px;}"
    ".row{display:flex;gap:8px;margin-top:14px;}"
    "button,a.btn{flex:1;text-align:center;text-decoration:none;padding:11px;border:none;"
    "border-radius:8px;font-size:14px;font-weight:600;cursor:pointer;}"
    ".pri{background:#1976d2;color:#fff;}.sec{background:#37474f;color:#fff;}"
    ".warn{background:#5d4037;color:#ffccbc;}"
    ".err{background:#4a1c1c;color:#ff8a80;padding:10px;border-radius:8px;margin-bottom:10px;font-size:13px;}"
    "</style></head><body><div class='card'>";

const char kHtmlTail[] PROGMEM =
    "</div><script>"
    "function pick(s){document.getElementById('ssid').value=s;document.getElementById('pass').focus();}"
    "function tog(){var p=document.getElementById('pass');p.type=(p.type==='password')?'text':'password';}"
    "</script></body></html>";

void ScanNearbyNetworks() {
  g_scanned_count = 0;
  const int found = WiFi.scanNetworks(false, false);
  if (found <= 0) {
    WiFi.scanDelete();
    return;
  }

  for (int i = 0; i < found; ++i) {
    const String raw_ssid = WiFi.SSID(i);
    if (raw_ssid.length() == 0 || raw_ssid.length() > core::WifiCredentials::kMaxSsidLen) {
      continue;
    }
    const int rssi_raw = WiFi.RSSI(i);
    const int8_t rssi =
        static_cast<int8_t>(rssi_raw < -127 ? -127 : (rssi_raw > 0 ? 0 : rssi_raw));
    const bool enc = (WiFi.encryptionType(i) != WIFI_AUTH_OPEN);

    // Deduplicate by SSID, keeping strongest RSSI.
    bool updated = false;
    for (std::size_t j = 0; j < g_scanned_count; ++j) {
      if (std::strcmp(g_scanned[j].ssid, raw_ssid.c_str()) == 0) {
        if (rssi > g_scanned[j].rssi) {
          g_scanned[j].rssi = rssi;
          g_scanned[j].encrypted = enc;
        }
        updated = true;
        break;
      }
    }
    if (updated) {
      continue;
    }

    if (g_scanned_count < kMaxScannedNetworks) {
      auto& slot = g_scanned[g_scanned_count++];
      std::snprintf(slot.ssid, sizeof(slot.ssid), "%s", raw_ssid.c_str());
      slot.rssi = rssi;
      slot.encrypted = enc;
    }
  }
  WiFi.scanDelete();

  // Sort scanned networks by descending RSSI.
  for (std::size_t i = 1; i < g_scanned_count; ++i) {
    const ScannedNetwork key = g_scanned[i];
    std::size_t j = i;
    while (j > 0 && g_scanned[j - 1].rssi < key.rssi) {
      g_scanned[j] = g_scanned[j - 1];
      --j;
    }
    g_scanned[j] = key;
  }
}

void SendMainPage(const char* error_msg = nullptr) {
  if (g_web == nullptr) {
    return;
  }
  String html;
  html.reserve(2800);
  html += FPSTR(kHtmlHead);
  html += F("<h1>BikeBridge Wi-Fi Setup</h1>"
            "<p>Select your 2.4 GHz Wi-Fi network so BikeBridge can connect to Zwift over Direct Connect.</p>");

  if (error_msg != nullptr && error_msg[0] != '\0') {
    html += F("<div class='err'>");
    html += error_msg;
    html += F("</div>");
  }

  html += F("<div class='nets'>");
  if (g_scanned_count == 0) {
    html += F("<div class='net'><span>No 2.4 GHz networks found</span></div>");
  } else {
    char esc_ssid[192];
    for (std::size_t i = 0; i < g_scanned_count; ++i) {
      core::HtmlEscape(g_scanned[i].ssid, esc_ssid, sizeof(esc_ssid));
      html += F("<div class='net' onclick=\"pick('");
      html += esc_ssid;
      html += F("')\"><span>");
      html += esc_ssid;
      html += F("</span><span class='rssi'>");
      html += g_scanned[i].encrypted ? F("WPA ") : F("Open ");
      html += String(static_cast<int>(g_scanned[i].rssi));
      html += F(" dBm</span></div>");
    }
  }
  html += F("</div>");

  char cur_esc[192] = "";
  core::HtmlEscape(net::ActiveWifiSsid(), cur_esc, sizeof(cur_esc));

  html += F("<form method='POST' action='/save'>"
            "<label for='ssid'>Wi-Fi Network (SSID)</label>"
            "<input id='ssid' name='ssid' type='text' maxlength='32' required value='");
  html += cur_esc;
  html += F("'><label for='pass'>Password (leave blank for open network)</label>"
            "<input id='pass' name='pass' type='password' maxlength='63'>"
            "<label style='font-size:12px'><input type='checkbox' onclick='tog()'> Show password</label>"
            "<div class='row'>"
            "<button class='pri' type='submit'>Save &amp; Connect</button>"
            "<a class='btn sec' href='/scan'>Rescan</a>"
            "</div></form>"
            "<div class='row'>"
            "<form style='flex:1' method='POST' action='/clear'>"
            "<button style='width:100%' class='warn' type='submit'>Forget Wi-Fi</button></form>"
            "<form style='flex:1' method='POST' action='/cancel'>"
            "<button style='width:100%' class='sec' type='submit'>Cancel</button></form>"
            "</div>");
  html += FPSTR(kHtmlTail);

  g_web->send(200, "text/html", html);
}

void HandleRedirectToPortal() {
  if (g_web == nullptr) {
    return;
  }
  g_web->sendHeader("Location", "http://192.168.4.1/", true);
  g_web->send(302, "text/plain", "");
}

void HandleSave() {
  if (g_web == nullptr) {
    return;
  }
  const String ssid = g_web->arg("ssid");
  const String pass = g_web->arg("pass");

  if (!core::ValidateWifiCredentials(ssid.c_str(), pass.c_str())) {
    SendMainPage("Invalid SSID (1-32 chars) or password (empty or 8-63 chars).");
    return;
  }

  core::WifiCredentials creds{};
  std::snprintf(creds.ssid, sizeof(creds.ssid), "%s", ssid.c_str());
  std::snprintf(creds.password, sizeof(creds.password), "%s", pass.c_str());
  if (!net::SaveWifiCredentials(creds)) {
    SendMainPage("Failed to save credentials to NVS.");
    return;
  }

  char esc_ssid[192] = "";
  core::HtmlEscape(creds.ssid, esc_ssid, sizeof(esc_ssid));

  String html;
  html.reserve(600);
  html += FPSTR(kHtmlHead);
  html += F("<h1>Wi-Fi Saved</h1><p>BikeBridge is restarting and connecting to <b>");
  html += esc_ssid;
  html += F("</b>. You can close this window and reconnect to your home Wi-Fi.</p>");
  html += FPSTR(kHtmlTail);
  g_web->send(200, "text/html", html);

  g_result = PortalResult::kSaved;
  g_result_ms = millis();
}

void HandleClear() {
  if (g_web == nullptr) {
    return;
  }
  net::ClearWifiCredentials();
  String html;
  html.reserve(500);
  html += FPSTR(kHtmlHead);
  html += F("<h1>Wi-Fi Cleared</h1><p>Saved Wi-Fi credentials were removed. BikeBridge will "
            "stay in setup mode.</p><div class='row'><a class='btn pri' href='/'>Back</a></div>");
  html += FPSTR(kHtmlTail);
  g_web->send(200, "text/html", html);

  g_result = PortalResult::kCleared;
  g_result_ms = millis();
}

void HandleCancel() {
  if (g_web == nullptr) {
    return;
  }
  String html;
  html.reserve(450);
  html += FPSTR(kHtmlHead);
  html += F("<h1>Setup Cancelled</h1><p>Returning to normal Wi-Fi mode...</p>");
  html += FPSTR(kHtmlTail);
  g_web->send(200, "text/html", html);

  g_result = PortalResult::kCancelled;
  g_result_ms = millis();
}

}  // namespace

bool Start() {
  if (g_active) {
    return true;
  }

  net::DisconnectWifi();
  WiFi.mode(WIFI_AP_STA);
  WiFi.setSleep(true);

  const IPAddress ap_ip(192, 168, 4, 1);
  const IPAddress subnet(255, 255, 255, 0);
  WiFi.softAPConfig(ap_ip, ap_ip, subnet);
  if (!WiFi.softAP(kPortalApSsid)) {
    Serial.println("[portal] Failed to start SoftAP");
    WiFi.mode(WIFI_STA);
    return false;
  }

  ScanNearbyNetworks();

  g_dns = new DNSServer();
  g_web = new WebServer(kHttpPort);
  g_dns->setErrorReplyCode(DNSReplyCode::NoError);
  g_dns->start(kDnsPort, "*", ap_ip);

  g_web->on("/", HTTP_GET, []() { SendMainPage(); });
  g_web->on("/scan", HTTP_GET, []() {
    ScanNearbyNetworks();
    HandleRedirectToPortal();
  });
  g_web->on("/save", HTTP_POST, HandleSave);
  g_web->on("/clear", HTTP_POST, HandleClear);
  g_web->on("/cancel", HTTP_POST, HandleCancel);

  // Common captive portal OS probe paths (Android, iOS/macOS, Windows).
  g_web->on("/generate_204", HTTP_GET, HandleRedirectToPortal);
  g_web->on("/gen_204", HTTP_GET, HandleRedirectToPortal);
  g_web->on("/hotspot-detect.html", HTTP_GET, HandleRedirectToPortal);
  g_web->on("/library/test/success.html", HTTP_GET, HandleRedirectToPortal);
  g_web->on("/connecttest.txt", HTTP_GET, HandleRedirectToPortal);
  g_web->on("/fwlink", HTTP_GET, HandleRedirectToPortal);
  g_web->onNotFound(HandleRedirectToPortal);

  g_web->begin();
  g_result = PortalResult::kNone;
  g_result_ms = 0;
  g_active = true;
  Serial.printf("[portal] Started AP '%s' at http://%s (found %u nets, heap=%u)\n", kPortalApSsid,
                kPortalIpText, static_cast<unsigned>(g_scanned_count), ESP.getFreeHeap());
  return true;
}

void Poll() {
  if (!g_active) {
    return;
  }
  if (g_dns != nullptr) {
    g_dns->processNextRequest();
  }
  if (g_web != nullptr) {
    g_web->handleClient();
  }
}

void Stop() {
  if (!g_active) {
    return;
  }
  if (g_web != nullptr) {
    g_web->stop();
    delete g_web;
    g_web = nullptr;
  }
  if (g_dns != nullptr) {
    g_dns->stop();
    delete g_dns;
    g_dns = nullptr;
  }
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(true);
  g_active = false;
  g_result = PortalResult::kNone;
  Serial.printf("[portal] Stopped (heap=%u)\n", ESP.getFreeHeap());
}

bool IsActive() { return g_active; }

PortalResult ConsumeResult() {
  if (g_result == PortalResult::kNone) {
    return PortalResult::kNone;
  }
  if (millis() - g_result_ms < kResponseFlushGraceMs) {
    return PortalResult::kNone;
  }
  const PortalResult res = g_result;
  g_result = PortalResult::kNone;
  return res;
}

}  // namespace bikebridge::portal
