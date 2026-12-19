#include <Arduino.h>
#include <lvgl.h>

#include <array>
#include <cstdio>

#include "board_esp32_2424s012c.h"
#include "bridge_core/bridge_state.h"
#include "bridge_core/mock_trainer.h"
#include "dircon/gatt_table.h"
#include "dircon/mdns_format.h"
#include "dircon/protocol.h"
#include "dircon/session.h"
#include "dircon_server.h"
#include "display_hal.h"
#include "wifi_mdns.h"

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
constexpr uint32_t kTelemetryIntervalMs = 1000;
constexpr uint32_t kUiRefreshIntervalMs = 500;
constexpr char kSerialNumber[] = "BB-0001";

dircon::GattTable g_gatt_table;
core::MockTrainer g_mock_trainer;
dircon::Session g_dircon_session(g_gatt_table, g_mock_trainer.Callbacks());

char g_mdns_uuids_txt[64] = "";
uint32_t g_last_telemetry_ms = 0;
uint32_t g_last_ui_ms = 0;
bool g_was_wifi_connected = false;

lv_obj_t* g_lbl_state = nullptr;
lv_obj_t* g_lbl_net = nullptr;
lv_obj_t* g_lbl_metrics = nullptr;
lv_obj_t* g_lbl_mode = nullptr;

void OnAfterDirconFrame(void* ctx);

net::DirconServer g_dircon_server(g_dircon_session, OnAfterDirconFrame, nullptr);

void FlushPendingIndications() {
  dircon::Uuid128 char_uuid{};
  std::array<uint8_t, core::kFtmsControlPointResponseBytes> ind_buf{};
  const std::size_t len =
      g_mock_trainer.TakePendingIndication(char_uuid, {ind_buf.data(), ind_buf.size()});
  if (len > 0) {
    g_dircon_server.SendNotification(char_uuid, {ind_buf.data(), len});
    const auto& t = g_mock_trainer.Telemetry();
    Serial.printf("[ftms] ControlPoint resp sent (op=0x%02X res=0x%02X, erg=%d target=%dW grade=%.2f%%)\n",
                  ind_buf[1], ind_buf[2], t.erg_active ? 1 : 0, t.erg_target_watts,
                  static_cast<double>(t.sim_grade_x100) / 100.0);
  }
}

void OnAfterDirconFrame(void* ctx) {
  (void)ctx;
  FlushPendingIndications();
}

void OnScreenClicked(lv_event_t* event) {
  (void)event;
  if (!display::IsAwake()) {
    display::Wake();
  }
  Serial.printf("[diag] heap=%u min_heap=%u rx=%lu tx=%lu\n", ESP.getFreeHeap(),
                ESP.getMinFreeHeap(), static_cast<unsigned long>(g_dircon_server.RxFrameCount()),
                static_cast<unsigned long>(g_dircon_server.TxFrameCount()));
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
  lv_label_set_text(g_lbl_metrics, "-- W  -- bpm");
  lv_obj_set_style_text_align(g_lbl_metrics, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_text_color(g_lbl_metrics, lv_color_hex(0xFFFFFF), 0);
  lv_obj_set_style_text_font(g_lbl_metrics, &lv_font_montserrat_24, 0);
  lv_obj_align(g_lbl_metrics, LV_ALIGN_CENTER, 0, 6);

  g_lbl_mode = lv_label_create(scr);
  lv_label_set_text(g_lbl_mode, "Mock FTMS+HR");
  lv_obj_set_style_text_align(g_lbl_mode, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_text_color(g_lbl_mode, lv_color_hex(0x66BB6A), 0);
  lv_obj_set_style_text_font(g_lbl_mode, &lv_font_montserrat_14, 0);
  lv_obj_align(g_lbl_mode, LV_ALIGN_CENTER, 0, 38);

  g_lbl_net = lv_label_create(scr);
  lv_label_set_text(g_lbl_net, "Starting Wi-Fi...");
  lv_obj_set_style_text_align(g_lbl_net, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_text_color(g_lbl_net, lv_color_hex(0xB0BEC5), 0);
  lv_obj_set_style_text_font(g_lbl_net, &lv_font_montserrat_14, 0);
  lv_obj_align(g_lbl_net, LV_ALIGN_CENTER, 0, 68);
}

core::BridgeState CurrentState() {
  if (g_dircon_server.IsClientConnected()) {
    return core::BridgeState::kBridging;
  }
  if (net::IsWifiConnected() && net::IsMdnsRunning() && g_dircon_server.IsListening()) {
    return core::BridgeState::kDirconAdvertising;
  }
  return core::BridgeState::kIdle;
}

void UpdateStatusScreen() {
  const core::BridgeState state = CurrentState();
  lv_label_set_text(g_lbl_state, core::BridgeStateName(state));

  if (state == core::BridgeState::kBridging) {
    lv_obj_set_style_text_color(g_lbl_state, lv_color_hex(0x66BB6A), 0);
  } else if (state == core::BridgeState::kDirconAdvertising) {
    lv_obj_set_style_text_color(g_lbl_state, lv_color_hex(0x4FC3F7), 0);
  } else {
    lv_obj_set_style_text_color(g_lbl_state, lv_color_hex(0xFFD54F), 0);
  }

  char buf[48];
  if (state == core::BridgeState::kBridging) {
    const auto& t = g_mock_trainer.Telemetry();
    std::snprintf(buf, sizeof(buf), "%dW  %ubpm", t.power_watts,
                  static_cast<unsigned>(t.heart_rate_bpm));
    lv_label_set_text(g_lbl_metrics, buf);

    if (t.erg_active) {
      std::snprintf(buf, sizeof(buf), "ERG %dW | %u rpm", t.erg_target_watts,
                    static_cast<unsigned>(t.cadence_rpm_x2 / 2));
    } else {
      std::snprintf(buf, sizeof(buf), "SIM %+.1f%% | %u rpm",
                    static_cast<double>(t.sim_grade_x100) / 100.0,
                    static_cast<unsigned>(t.cadence_rpm_x2 / 2));
    }
    lv_label_set_text(g_lbl_mode, buf);
  } else {
    lv_label_set_text(g_lbl_metrics, "Ready :36866");
    lv_label_set_text(g_lbl_mode, "Mock FTMS + HR");
  }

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

void PublishMockTelemetry() {
  g_mock_trainer.Step1Hz();
  if (!g_dircon_server.IsClientConnected()) {
    return;
  }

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
    g_dircon_server.SendNotification(dircon::uuids::kCharHeartRateMeasurement, {hr.data(), hr_len});
  }
}

}  // namespace

void setup() {
  Serial.begin(kSerialBaudRate);
  delay(500);

  Serial.println();
  Serial.println("=== BikeBridge Firmware (M2: DIRCON over Wi-Fi) ===");
  Serial.printf("Board: %s (GC9A01 %dx%d + CST816S)\n", board::kBoardName, board::kDisplayWidth,
                board::kDisplayHeight);
  Serial.printf("Free heap at boot: %u bytes\n", ESP.getFreeHeap());

  display::Init();
  BuildStatusScreen();
  display::Tick();

  g_mock_trainer.PopulateGattTable(g_gatt_table);

  // Advertise FTMS (0x1826) and HRS (0x180D) in mDNS TXT while exposing FTMS + HRS + DIS in GATT.
  dircon::GattTable mdns_services;
  mdns_services.AddService(dircon::uuids::kServiceFtms);
  mdns_services.AddService(dircon::uuids::kServiceHrs);
  dircon::FormatBleServiceUuids(mdns_services, dircon::MdnsUuidFormat::kShort16Bit, g_mdns_uuids_txt,
                                sizeof(g_mdns_uuids_txt));

#if BIKEBRIDGE_HAS_SECRETS
  net::InitWifi(BIKEBRIDGE_WIFI_SSID, BIKEBRIDGE_WIFI_PASSWORD);
#else
  Serial.println("[net] include/secrets.h not found; copy include/secrets.example.h to enable Wi-Fi");
#endif

  UpdateStatusScreen();
  display::Tick();
}

void loop() {
  net::PollWifi();

  const bool wifi_connected = net::IsWifiConnected();
  if (wifi_connected && !g_was_wifi_connected) {
    char ip_buf[24] = {};
    net::LocalIpString(ip_buf, sizeof(ip_buf));
    Serial.printf("[net] Wi-Fi connected! IP=%s, free_heap=%u, min_heap=%u\n", ip_buf,
                  ESP.getFreeHeap(), ESP.getMinFreeHeap());
    net::StartMdns(g_mdns_uuids_txt, kSerialNumber, dircon::kDefaultTcpPort);
    g_dircon_server.Begin(dircon::kDefaultTcpPort);
  } else if (!wifi_connected && g_was_wifi_connected) {
    Serial.println("[net] Wi-Fi link lost");
    net::StopMdns();
  }
  g_was_wifi_connected = wifi_connected;

  g_dircon_server.Poll();
  FlushPendingIndications();

  const uint32_t now = millis();
  if (now - g_last_telemetry_ms >= kTelemetryIntervalMs) {
    g_last_telemetry_ms = now;
    PublishMockTelemetry();
  }

  if (now - g_last_ui_ms >= kUiRefreshIntervalMs) {
    g_last_ui_ms = now;
    UpdateStatusScreen();
  }

  display::Tick();
  delay(kLoopDelayMs);
}
