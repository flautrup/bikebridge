#include <Arduino.h>
#include <lvgl.h>

#include <array>
#include <cstdio>

#include "board_esp32_2424s012c.h"
#include "bridge_core/bridge_controller.h"
#include "bridge_core/bridge_state.h"
#include "bridge_core/mock_trainer.h"
#include "dircon/gatt_table.h"
#include "dircon/mdns_format.h"
#include "dircon/protocol.h"
#include "dircon/session.h"
#include "dircon_server.h"
#include "display_hal.h"
#include "wifi_mdns.h"

#ifndef BIKEBRIDGE_MOCK_MODE
#define BIKEBRIDGE_MOCK_MODE 0
#endif

#if !BIKEBRIDGE_MOCK_MODE
#include "ble_central.h"
#endif

#if __has_include("secrets.h")
#include "secrets.h"
#define BIKEBRIDGE_HAS_SECRETS 1
#else
#define BIKEBRIDGE_HAS_SECRETS 0
#define BIKEBRIDGE_WIFI_SSID ""
#define BIKEBRIDGE_WIFI_PASSWORD ""
#endif

namespace {

using namespace bikebridge;

constexpr uint32_t kSerialBaudRate = 115200;
constexpr uint32_t kLoopDelayMs = 5;
constexpr uint32_t kUiRefreshIntervalMs = 500;
constexpr uint16_t kDiagTcpPort = 36867;
constexpr char kSerialNumber[] = "BB-0001";

dircon::GattTable g_gatt_table;
char g_mdns_uuids_txt[64] = "";
uint32_t g_last_ui_ms = 0;
bool g_was_wifi_connected = false;

lv_obj_t* g_lbl_state = nullptr;
lv_obj_t* g_lbl_metrics = nullptr;
lv_obj_t* g_lbl_sensors = nullptr;
lv_obj_t* g_lbl_net = nullptr;

#if BIKEBRIDGE_MOCK_MODE
constexpr uint32_t kTelemetryIntervalMs = 1000;
core::MockTrainer g_mock_trainer;
dircon::Session g_dircon_session(g_gatt_table, g_mock_trainer.Callbacks());
uint32_t g_last_telemetry_ms = 0;

void OnAfterDirconFrame(void* ctx);
net::DirconServer g_dircon_server(g_dircon_session, OnAfterDirconFrame, nullptr);

void FlushPendingIndications() {
  dircon::Uuid128 char_uuid{};
  std::array<uint8_t, core::kFtmsControlPointResponseBytes> ind_buf{};
  const std::size_t len =
      g_mock_trainer.TakePendingIndication(char_uuid, {ind_buf.data(), ind_buf.size()});
  if (len > 0) {
    g_dircon_server.SendNotification(char_uuid, {ind_buf.data(), len});
  }
}

void OnAfterDirconFrame(void* ctx) {
  (void)ctx;
  FlushPendingIndications();
}
#else
core::BridgeController g_controller;
ble::BleCentral g_ble_central(g_gatt_table);

bool OnDirconWrite(void* ctx, const dircon::Uuid128& char_uuid, dircon::ConstByteSpan value,
                   dircon::ByteSpan out_response, std::size_t& out_response_len) {
  (void)ctx;
  return g_ble_central.WriteCharacteristic(char_uuid, value, out_response, out_response_len);
}

dircon::SessionCallbacks MakeLiveSessionCallbacks() {
  dircon::SessionCallbacks cbs{};
  cbs.on_write = OnDirconWrite;
  return cbs;
}

dircon::Session g_dircon_session(g_gatt_table, MakeLiveSessionCallbacks());
net::DirconServer g_dircon_server(g_dircon_session);
WiFiServer g_diag_server(kDiagTcpPort, 1);
bool g_was_dircon_client_connected = false;

void PollDiagServer() {
  if (!g_diag_server.hasClient()) {
    return;
  }
  WiFiClient client = g_diag_server.accept();
  if (!client) {
    return;
  }
  char header[256];
  std::snprintf(header, sizeof(header),
                "BikeBridge M3.1 Diag\nheap=%u min_heap=%u\ntrainer=%s [%s] (%s)\nhr=%s (%s)\n"
                "dircon_client=%d rx=%lu tx=%lu drop=%lu\n--- BLE Log ---\n",
                ESP.getFreeHeap(), ESP.getMinFreeHeap(),
                g_ble_central.IsTrainerConnected() ? "OK" : "--",
                g_ble_central.TrainerProtocolName(), g_ble_central.TrainerName(),
                g_ble_central.IsHrConnected() ? "OK" : "--", g_ble_central.HrName(),
                g_dircon_server.IsClientConnected() ? 1 : 0,
                static_cast<unsigned long>(g_dircon_server.RxFrameCount()),
                static_cast<unsigned long>(g_dircon_server.TxFrameCount()),
                static_cast<unsigned long>(g_ble_central.DroppedNotifications()));
  client.print(header);
  char log_buf[1024];
  const std::size_t n = g_ble_central.FormatDiagLog(log_buf, sizeof(log_buf));
  if (n > 0) {
    client.write(reinterpret_cast<const uint8_t*>(log_buf), n);
  }
  const char* prev = g_ble_central.PreviousBootDiagLog();
  if (prev != nullptr && prev[0] != '\0') {
    client.print("--- Previous Boot BLE Log (NVS) ---\n");
    client.print(prev);
  }
  client.flush();
  client.stop();
}
#endif

void OnScreenClicked(lv_event_t* event) {
  (void)event;
  if (!display::IsAwake()) {
    display::Wake();
  }
#if BIKEBRIDGE_MOCK_MODE
  Serial.printf("[diag] mode=MOCK heap=%u min_heap=%u rx=%lu tx=%lu\n", ESP.getFreeHeap(),
                ESP.getMinFreeHeap(), static_cast<unsigned long>(g_dircon_server.RxFrameCount()),
                static_cast<unsigned long>(g_dircon_server.TxFrameCount()));
#else
  Serial.printf("[diag] mode=BLE heap=%u min_heap=%u trainer=%s(%s) hr=%s(%s) rx=%lu tx=%lu drop=%lu\n",
                ESP.getFreeHeap(), ESP.getMinFreeHeap(),
                g_ble_central.IsTrainerConnected() ? "OK" : "--", g_ble_central.TrainerName(),
                g_ble_central.IsHrConnected() ? "OK" : "--", g_ble_central.HrName(),
                static_cast<unsigned long>(g_dircon_server.RxFrameCount()),
                static_cast<unsigned long>(g_dircon_server.TxFrameCount()),
                static_cast<unsigned long>(g_ble_central.DroppedNotifications()));
  const char* prev = g_ble_central.PreviousBootDiagLog();
  if (prev != nullptr && prev[0] != '\0') {
    Serial.println("--- Previous Boot BLE Log (NVS) ---");
    Serial.print(prev);
  }
  char cur_log[1024];
  if (g_ble_central.FormatDiagLog(cur_log, sizeof(cur_log)) > 0) {
    Serial.println("--- Current Boot BLE Log ---");
    Serial.print(cur_log);
  }
#endif
}

void BuildStatusScreen() {
  lv_obj_t* scr = lv_scr_act();
  lv_obj_set_style_bg_color(scr, lv_color_hex(0x0D0D0D), 0);
  lv_obj_set_style_bg_opa(scr, LV_OPA_100, 0);
  lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(scr, OnScreenClicked, LV_EVENT_CLICKED, nullptr);

  lv_obj_t* title = lv_label_create(scr);
  lv_label_set_text(title, "BikeBridge");
  lv_obj_set_style_text_color(title, lv_color_hex(0x4FC3F7), 0);
  lv_obj_set_style_text_font(title, &lv_font_montserrat_24, 0);
  lv_obj_align(title, LV_ALIGN_CENTER, 0, -64);

  g_lbl_state = lv_label_create(scr);
  lv_label_set_text(g_lbl_state, "IDLE");
  lv_obj_set_style_text_align(g_lbl_state, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_text_color(g_lbl_state, lv_color_hex(0xFFD54F), 0);
  lv_obj_set_style_text_font(g_lbl_state, &lv_font_montserrat_14, 0);
  lv_obj_align(g_lbl_state, LV_ALIGN_CENTER, 0, -32);

  g_lbl_metrics = lv_label_create(scr);
  lv_label_set_text(g_lbl_metrics, "--W  --bpm");
  lv_obj_set_style_text_align(g_lbl_metrics, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_text_color(g_lbl_metrics, lv_color_hex(0xFFFFFF), 0);
  lv_obj_set_style_text_font(g_lbl_metrics, &lv_font_montserrat_24, 0);
  lv_obj_align(g_lbl_metrics, LV_ALIGN_CENTER, 0, 6);

  g_lbl_sensors = lv_label_create(scr);
  lv_label_set_text(g_lbl_sensors, "T:--  H:--");
  lv_obj_set_style_text_align(g_lbl_sensors, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_text_color(g_lbl_sensors, lv_color_hex(0x66BB6A), 0);
  lv_obj_set_style_text_font(g_lbl_sensors, &lv_font_montserrat_14, 0);
  lv_obj_align(g_lbl_sensors, LV_ALIGN_CENTER, 0, 38);

  g_lbl_net = lv_label_create(scr);
  lv_label_set_text(g_lbl_net, "Starting Wi-Fi...");
  lv_obj_set_style_text_align(g_lbl_net, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_text_color(g_lbl_net, lv_color_hex(0xB0BEC5), 0);
  lv_obj_set_style_text_font(g_lbl_net, &lv_font_montserrat_14, 0);
  lv_obj_align(g_lbl_net, LV_ALIGN_CENTER, 0, 68);
}

void UpdateStatusScreen() {
#if BIKEBRIDGE_MOCK_MODE
  core::BridgeState state = core::BridgeState::kIdle;
  if (g_dircon_server.IsClientConnected()) {
    state = core::BridgeState::kBridging;
  } else if (net::IsWifiConnected() && net::IsMdnsRunning() && g_dircon_server.IsListening()) {
    state = core::BridgeState::kDirconAdvertising;
  }
#else
  const core::BridgeState state = g_controller.ComputeState();
#endif

  lv_label_set_text(g_lbl_state, core::BridgeStateName(state));
  if (state == core::BridgeState::kBridging) {
    lv_obj_set_style_text_color(g_lbl_state, lv_color_hex(0x66BB6A), 0);
  } else if (state == core::BridgeState::kDirconAdvertising ||
             state == core::BridgeState::kBleConnected) {
    lv_obj_set_style_text_color(g_lbl_state, lv_color_hex(0x4FC3F7), 0);
  } else {
    lv_obj_set_style_text_color(g_lbl_state, lv_color_hex(0xFFD54F), 0);
  }

  char buf[48];
#if BIKEBRIDGE_MOCK_MODE
  const auto& t = g_mock_trainer.Telemetry();
  if (state == core::BridgeState::kBridging) {
    std::snprintf(buf, sizeof(buf), "%dW  %ubpm", t.power_watts,
                  static_cast<unsigned>(t.heart_rate_bpm));
    lv_label_set_text(g_lbl_metrics, buf);
    lv_label_set_text(g_lbl_sensors, t.erg_active ? "Mock ERG" : "Mock SIM");
  } else {
    lv_label_set_text(g_lbl_metrics, "Ready :36866");
    lv_label_set_text(g_lbl_sensors, "Mock FTMS + HR");
  }
#else
  const auto& t = g_controller.Telemetry();
  char pwr_str[12] = "--W";
  char hr_str[12] = "--bpm";
  if (t.has_power) {
    std::snprintf(pwr_str, sizeof(pwr_str), "%dW", t.power_watts);
  }
  if (t.has_hr) {
    std::snprintf(hr_str, sizeof(hr_str), "%ubpm", static_cast<unsigned>(t.heart_rate_bpm));
  }
  std::snprintf(buf, sizeof(buf), "%s  %s", pwr_str, hr_str);
  lv_label_set_text(g_lbl_metrics, buf);

  if (t.has_cadence) {
    std::snprintf(buf, sizeof(buf), "T:%s H:%s %urpm",
                  g_ble_central.IsTrainerConnected() ? "OK" : "--",
                  g_ble_central.IsHrConnected() ? "OK" : "--",
                  static_cast<unsigned>(t.cadence_rpm_x2 / 2));
  } else {
    std::snprintf(buf, sizeof(buf), "T:%s  H:%s%s",
                  g_ble_central.IsTrainerConnected() ? "OK" : "--",
                  g_ble_central.IsHrConnected() ? "OK" : "--",
                  g_ble_central.IsScanning() ? " [scan]" : "");
  }
  lv_label_set_text(g_lbl_sensors, buf);
  lv_obj_set_style_text_color(
      g_lbl_sensors,
      (g_ble_central.IsTrainerConnected() && g_ble_central.IsHrConnected())
          ? lv_color_hex(0x66BB6A)
          : lv_color_hex(0xFFD54F),
      0);
#endif

#if BIKEBRIDGE_HAS_SECRETS
  char ip_buf[24] = {};
  if (net::LocalIpString(ip_buf, sizeof(ip_buf))) {
    lv_label_set_text(g_lbl_net, ip_buf);
  } else {
    lv_label_set_text(g_lbl_net, "Wi-Fi connecting...");
  }
#else
  lv_label_set_text(g_lbl_net, "Add include/secrets.h");
#endif
}

}  // namespace

void setup() {
  Serial.begin(kSerialBaudRate);
  delay(500);

  Serial.println();
#if BIKEBRIDGE_MOCK_MODE
  Serial.println("=== BikeBridge Firmware (M2/Mock Mode) ===");
#else
  Serial.println("=== BikeBridge Firmware (M3: NimBLE BLE -> DIRCON Bridge) ===");
#endif
  Serial.printf("Board: %s (GC9A01 %dx%d + CST816S)\n", board::kBoardName, board::kDisplayWidth,
                board::kDisplayHeight);
  Serial.printf("Free heap at boot: %u bytes\n", ESP.getFreeHeap());

  display::Init();
  BuildStatusScreen();
  display::Tick();

#if BIKEBRIDGE_MOCK_MODE
  g_mock_trainer.PopulateGattTable(g_gatt_table);
#else
  g_controller.PopulateDefaultGattTable(g_gatt_table);
#endif

  // Advertise FTMS (0x1826) and HRS (0x180D) in mDNS TXT while exposing FTMS + HRS + DIS in GATT.
  dircon::GattTable mdns_services;
  mdns_services.AddService(dircon::uuids::kServiceFtms);
  mdns_services.AddService(dircon::uuids::kServiceHrs);
  dircon::FormatBleServiceUuids(mdns_services, dircon::MdnsUuidFormat::kShort16Bit, g_mdns_uuids_txt,
                                sizeof(g_mdns_uuids_txt));

#if !BIKEBRIDGE_MOCK_MODE
  g_ble_central.Begin();
#endif

#if BIKEBRIDGE_HAS_SECRETS
  net::InitWifi(BIKEBRIDGE_WIFI_SSID, BIKEBRIDGE_WIFI_PASSWORD);
#else
  Serial.println("[net] include/secrets.h not found; copy include/secrets.example.h to enable Wi-Fi");
#endif

  Serial.printf("[mem] After init: free_heap=%u min_heap=%u\n", ESP.getFreeHeap(),
                ESP.getMinFreeHeap());
  UpdateStatusScreen();
  display::Tick();
}

void loop() {
  const uint32_t now = millis();
  net::PollWifi();

  const bool wifi_connected = net::IsWifiConnected();
  if (wifi_connected && !g_was_wifi_connected) {
    char ip_buf[24] = {};
    net::LocalIpString(ip_buf, sizeof(ip_buf));
    Serial.printf("[net] Wi-Fi connected! IP=%s, free_heap=%u, min_heap=%u\n", ip_buf,
                  ESP.getFreeHeap(), ESP.getMinFreeHeap());
    net::StartMdns(g_mdns_uuids_txt, kSerialNumber, dircon::kDefaultTcpPort);
    g_dircon_server.Begin(dircon::kDefaultTcpPort);
#if !BIKEBRIDGE_MOCK_MODE
    g_diag_server.begin(kDiagTcpPort, 1);
#endif
  } else if (!wifi_connected && g_was_wifi_connected) {
    Serial.println("[net] Wi-Fi link lost");
    net::StopMdns();
  }
  g_was_wifi_connected = wifi_connected;

#if BIKEBRIDGE_MOCK_MODE
  g_dircon_server.Poll();
  FlushPendingIndications();

  if (now - g_last_telemetry_ms >= kTelemetryIntervalMs) {
    g_last_telemetry_ms = now;
    g_mock_trainer.Step1Hz();
    if (g_dircon_server.IsClientConnected()) {
      const auto& t = g_mock_trainer.Telemetry();
      std::array<uint8_t, core::kIndoorBikeDataBytes> ibd{};
      const std::size_t ibd_len = core::EncodeIndoorBikeData(
          t.speed_kmh_x100, t.cadence_rpm_x2, t.power_watts, {ibd.data(), ibd.size()});
      if (ibd_len > 0) {
        g_dircon_server.SendNotification(dircon::uuids::kCharIndoorBikeData, {ibd.data(), ibd_len});
      }
      std::array<uint8_t, core::kHeartRateMeasurementBytes> hr{};
      const std::size_t hr_len =
          core::EncodeHeartRateMeasurement(t.heart_rate_bpm, {hr.data(), hr.size()});
      if (hr_len > 0) {
        g_dircon_server.SendNotification(dircon::uuids::kCharHeartRateMeasurement,
                                         {hr.data(), hr_len});
      }
    }
  }
#else
  g_ble_central.Poll();

  g_controller.SetBleScanning(g_ble_central.IsScanning());
  g_controller.SetTrainerConnected(g_ble_central.IsTrainerConnected());
  g_controller.SetHrConnected(g_ble_central.IsHrConnected());
  g_controller.SetDirconAdvertising(wifi_connected && net::IsMdnsRunning() &&
                                    g_dircon_server.IsListening());
  g_controller.SetDirconClientConnected(g_dircon_server.IsClientConnected());

  core::QueuedNotification notif{};
  while (g_ble_central.PopNotification(notif)) {
    g_controller.OnNotification(notif.char_uuid, notif.DataSpan(), now);
    g_dircon_server.SendNotification(notif.char_uuid, notif.DataSpan());
  }

  g_dircon_server.Poll();
  const bool dircon_connected = g_dircon_server.IsClientConnected();
  if (g_was_dircon_client_connected && !dircon_connected) {
    g_ble_central.ResetTrainerResistance();
  }
  g_was_dircon_client_connected = dircon_connected;
  g_controller.SetDirconClientConnected(dircon_connected);

  PollDiagServer();
  g_controller.ExpireStale(now);
#endif

  if (now - g_last_ui_ms >= kUiRefreshIntervalMs) {
    g_last_ui_ms = now;
    UpdateStatusScreen();
  }

  display::Tick();
  delay(kLoopDelayMs);
}
