#include <Arduino.h>
#include <esp_system.h>

#include <array>
#include <cstdio>

#include "board_esp32_2424s012c.h"
#include "bridge_core/bridge_controller.h"
#include "bridge_core/bridge_state.h"
#include "bridge_core/mock_trainer.h"
#include "bridge_core/ui_model.h"
#include "bridge_core/wifi_config.h"
#include "dircon/gatt_table.h"
#include "dircon/mdns_format.h"
#include "dircon/protocol.h"
#include "dircon/session.h"
#include "dircon_server.h"
#include "display_hal.h"
#include "ui.h"
#include "wifi_mdns.h"
#include "wifi_portal.h"

#ifndef BIKEBRIDGE_MOCK_MODE
#define BIKEBRIDGE_MOCK_MODE 0
#endif

#if !BIKEBRIDGE_MOCK_MODE
#include "ble_central.h"
#endif

namespace {

using namespace bikebridge;

constexpr uint32_t kSerialBaudRate = 115200;
constexpr uint32_t kLoopDelayMs = 5;
constexpr uint32_t kUiRefreshIntervalMs = 500;
constexpr uint16_t kDiagTcpPort = 36867;
constexpr char kSerialNumber[] = "BB-0001";

dircon::GattTable g_gatt_table;
char g_mdns_uuids_txt[192] = "";
uint32_t g_last_ui_ms = 0;
bool g_force_ui_refresh = true;
bool g_was_wifi_connected = false;
core::DisplaySleepPolicy g_sleep_policy(core::DisplaySleepPolicy::kDefaultIdleTimeoutMs,
                                        core::DisplaySleepPolicy::kDefaultWakeGuardMs);
core::SplashPolicy g_splash_policy(core::SplashPolicy::kDefaultDurationMs);
core::WifiProvisioningPolicy g_wifi_policy(core::WifiProvisioningPolicy::kDefaultBootTimeoutMs,
                                           core::WifiProvisioningPolicy::kDefaultPortalRetryMs);
uint32_t g_last_seen_touch_ms = 0;
const char* g_reset_reason_str = "UNKNOWN";

const char* ResetReasonName(esp_reset_reason_t reason) {
  switch (reason) {
    case ESP_RST_POWERON:
      return "POWERON";
    case ESP_RST_SW:
      return "SW";
    case ESP_RST_PANIC:
      return "PANIC";
    case ESP_RST_INT_WDT:
      return "INT_WDT";
    case ESP_RST_TASK_WDT:
      return "TASK_WDT";
    case ESP_RST_WDT:
      return "WDT";
    case ESP_RST_BROWNOUT:
      return "BROWNOUT";
    default:
      return "OTHER";
  }
}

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

bool OnDirconRead(void* ctx, const dircon::Uuid128& char_uuid, dircon::ByteSpan out_value,
                  std::size_t& out_len) {
  (void)ctx;
  return g_ble_central.ReadCharacteristic(char_uuid, out_value, out_len);
}

bool OnDirconWrite(void* ctx, const dircon::Uuid128& char_uuid, dircon::ConstByteSpan value,
                   dircon::ByteSpan out_response, std::size_t& out_response_len) {
  (void)ctx;
  return g_ble_central.WriteCharacteristic(char_uuid, value, out_response, out_response_len);
}

void OnDirconNotifyChange(void* ctx, const dircon::Uuid128& char_uuid, bool enabled) {
  (void)ctx;
  g_ble_central.SetNotificationEnabled(char_uuid, enabled);
}

dircon::SessionCallbacks MakeLiveSessionCallbacks() {
  dircon::SessionCallbacks cbs{};
  cbs.on_read = OnDirconRead;
  cbs.on_write = OnDirconWrite;
  cbs.on_notify_change = OnDirconNotifyChange;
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
  static char header[384];
  std::snprintf(header, sizeof(header),
                "BikeBridge M6 Diag\nrst=%s mode=%s uuids=%s\nheap=%u min_heap=%u\n"
                "trainer=%s [%s] (%s) pref=%s\nhr=%s (%s) pref=%s\n"
                "dircon_client=%d rx=%lu tx=%lu drop=%lu\n--- BLE Log ---\n",
                g_reset_reason_str, core::BridgeModeName(g_ble_central.ActiveBridgeMode()),
                g_mdns_uuids_txt, ESP.getFreeHeap(), ESP.getMinFreeHeap(),
                g_ble_central.IsTrainerConnected() ? "OK" : "--",
                g_ble_central.TrainerProtocolName(), g_ble_central.TrainerName(),
                g_ble_central.PreferredTrainerMac()[0] != '\0' ? g_ble_central.PreferredTrainerMac()
                                                               : "auto",
                g_ble_central.IsHrConnected() ? "OK" : "--", g_ble_central.HrName(),
                g_ble_central.PreferredHrMac()[0] != '\0' ? g_ble_central.PreferredHrMac() : "auto",
                g_dircon_server.IsClientConnected() ? 1 : 0,
                static_cast<unsigned long>(g_dircon_server.RxFrameCount()),
                static_cast<unsigned long>(g_dircon_server.TxFrameCount()),
                static_cast<unsigned long>(g_ble_central.DroppedNotifications()));
  client.print(header);
  static char log_buf[1024];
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

void StartStaFromNvs() {
  core::WifiCredentials creds{};
  if (net::LoadWifiCredentials(creds)) {
    net::InitWifi(creds.ssid, creds.password);
  }
}

void EnterCaptivePortal() {
  g_dircon_server.Stop();
  g_was_wifi_connected = false;
  if (portal::Start()) {
    ui::ShowScreen(core::ScreenId::kStatus);
    g_force_ui_refresh = true;
  }
}

void LeaveCaptivePortalToSta() {
  portal::Stop();
  StartStaFromNvs();
  g_force_ui_refresh = true;
}

void DumpDiagToSerial() {
#if BIKEBRIDGE_MOCK_MODE
  Serial.printf("[diag] mode=MOCK heap=%u min_heap=%u rx=%lu tx=%lu\n", ESP.getFreeHeap(),
                ESP.getMinFreeHeap(), static_cast<unsigned long>(g_dircon_server.RxFrameCount()),
                static_cast<unsigned long>(g_dircon_server.TxFrameCount()));
#else
  Serial.printf(
      "[diag] mode=BLE heap=%u min_heap=%u trainer=%s(%s) hr=%s(%s) rx=%lu tx=%lu drop=%lu\n",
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
  static char cur_log[1024];
  if (g_ble_central.FormatDiagLog(cur_log, sizeof(cur_log)) > 0) {
    Serial.println("--- Current Boot BLE Log ---");
    Serial.print(cur_log);
  }
#endif
}

void HandleUiActions(uint32_t now) {
  ui::UiAction action{};
  while (ui::PopAction(action)) {
    switch (action.type) {
      case ui::ActionType::kSelectTrainer:
#if !BIKEBRIDGE_MOCK_MODE
        g_ble_central.SelectTrainer(action.mac, action.name);
#endif
        g_force_ui_refresh = true;
        break;
      case ui::ActionType::kSelectHr:
#if !BIKEBRIDGE_MOCK_MODE
        g_ble_central.SelectHr(action.mac, action.name);
#endif
        g_force_ui_refresh = true;
        break;
      case ui::ActionType::kAutoTrainer:
#if !BIKEBRIDGE_MOCK_MODE
        g_ble_central.ClearPreferredTrainer();
#endif
        g_force_ui_refresh = true;
        break;
      case ui::ActionType::kAutoHr:
#if !BIKEBRIDGE_MOCK_MODE
        g_ble_central.ClearPreferredHr();
#endif
        g_force_ui_refresh = true;
        break;
      case ui::ActionType::kRescan:
#if !BIKEBRIDGE_MOCK_MODE
        g_ble_central.TriggerRescan();
#endif
        g_force_ui_refresh = true;
        break;
      case ui::ActionType::kDumpDiag:
        DumpDiagToSerial();
        break;
      case ui::ActionType::kToggleBridgeMode:
#if !BIKEBRIDGE_MOCK_MODE
        g_dircon_server.DisconnectClient("bridge mode toggled");
        g_ble_central.ToggleBridgeMode();
#endif
        g_force_ui_refresh = true;
        break;
      case ui::ActionType::kToggleWifiPortal:
        if (portal::IsActive()) {
          if (g_wifi_policy.ExitPortal(now)) {
            LeaveCaptivePortalToSta();
          }
        } else if (g_wifi_policy.RequestPortal(now, g_dircon_server.IsClientConnected())) {
          EnterCaptivePortal();
        }
        break;
      case ui::ActionType::kNone:
      default:
        break;
    }
  }
}

void RefreshUi() {
  static ui::UiSnapshot snap{};
  snap = ui::UiSnapshot{};
  snap.wifi_portal_active = portal::IsActive();
  snap.wifi_connected = !snap.wifi_portal_active && net::IsWifiConnected();
  snap.dircon_ready =
      snap.wifi_connected && net::IsMdnsRunning() && g_dircon_server.IsListening();
  snap.dircon_client_connected = g_dircon_server.IsClientConnected();
  snap.rx_frames = g_dircon_server.RxFrameCount();
  snap.tx_frames = g_dircon_server.TxFrameCount();
  snap.free_heap_bytes = ESP.getFreeHeap();

  char ip_buf[24] = {};
  if (snap.wifi_connected && net::LocalIpString(ip_buf, sizeof(ip_buf))) {
    std::snprintf(snap.ip_text, sizeof(snap.ip_text), "%s:%u", ip_buf,
                  static_cast<unsigned>(dircon::kDefaultTcpPort));
  } else if (net::ActiveWifiSsid()[0] != '\0') {
    std::snprintf(snap.ip_text, sizeof(snap.ip_text), "Wi-Fi connecting...");
  } else {
    std::snprintf(snap.ip_text, sizeof(snap.ip_text), "Wi-Fi not set");
  }

#if BIKEBRIDGE_MOCK_MODE
  if (snap.dircon_client_connected) {
    snap.state = core::BridgeState::kBridging;
  } else if (snap.dircon_ready) {
    snap.state = core::BridgeState::kDirconAdvertising;
  } else {
    snap.state = core::BridgeState::kIdle;
  }
  const auto& t = g_mock_trainer.Telemetry();
  snap.trainer_connected = true;
  snap.hr_connected = true;
  std::snprintf(snap.trainer_protocol, sizeof(snap.trainer_protocol), "MOCK");
  std::snprintf(snap.trainer_name, sizeof(snap.trainer_name), "%s",
                t.erg_active ? "Mock ERG" : "Mock SIM");
  std::snprintf(snap.hr_name, sizeof(snap.hr_name), "Mock HR");
  snap.has_power = true;
  snap.power_watts = t.power_watts;
  snap.has_cadence = true;
  snap.cadence_rpm = static_cast<uint16_t>(t.cadence_rpm_x2 / 2);
  snap.has_hr = true;
  snap.heart_rate_bpm = t.heart_rate_bpm;
#else
  snap.state = g_controller.ComputeState();
  const auto& t = g_controller.Telemetry();
  snap.has_power = t.has_power;
  snap.power_watts = t.power_watts;
  snap.has_cadence = t.has_cadence;
  snap.cadence_rpm = static_cast<uint16_t>(t.cadence_rpm_x2 / 2);
  snap.has_hr = t.has_hr;
  snap.heart_rate_bpm = t.heart_rate_bpm;

  snap.ble_scanning = g_ble_central.IsScanning();
  snap.bridge_mode = g_ble_central.ActiveBridgeMode();
  snap.trainer_connected = g_ble_central.IsTrainerConnected();
  snap.hr_connected = g_ble_central.IsHrConnected();
  std::snprintf(snap.trainer_protocol, sizeof(snap.trainer_protocol), "%s",
                g_ble_central.TrainerProtocolName());
  std::snprintf(snap.trainer_name, sizeof(snap.trainer_name), "%s", g_ble_central.TrainerName());
  std::snprintf(snap.hr_name, sizeof(snap.hr_name), "%s", g_ble_central.HrName());
  std::snprintf(snap.connected_trainer_mac, sizeof(snap.connected_trainer_mac), "%s",
                g_ble_central.ConnectedTrainerMac());
  std::snprintf(snap.connected_hr_mac, sizeof(snap.connected_hr_mac), "%s",
                g_ble_central.ConnectedHrMac());
  std::snprintf(snap.preferred_trainer_mac, sizeof(snap.preferred_trainer_mac), "%s",
                g_ble_central.PreferredTrainerMac());
  std::snprintf(snap.preferred_hr_mac, sizeof(snap.preferred_hr_mac), "%s",
                g_ble_central.PreferredHrMac());
  g_ble_central.CopyDiscoveredTrainers(snap.trainers);
  g_ble_central.CopyDiscoveredHrs(snap.hrs);
#endif

  ui::Update(snap);
}

bool IsActiveRide() {
  if (g_splash_policy.IsActive() || portal::IsActive() || g_dircon_server.IsClientConnected()) {
    return true;
  }
#if BIKEBRIDGE_MOCK_MODE
  return g_mock_trainer.Telemetry().power_watts > 0;
#else
  const auto& t = g_controller.Telemetry();
  return t.has_power && t.power_watts > 0;
#endif
}

}  // namespace

void setup() {
  Serial.begin(kSerialBaudRate);
  delay(500);

  g_reset_reason_str = ResetReasonName(esp_reset_reason());
  Serial.println();
#if BIKEBRIDGE_MOCK_MODE
  Serial.println("=== BikeBridge Firmware (M6 / Mock Mode) ===");
#else
  Serial.println("=== BikeBridge Firmware (M6: Captive Portal + 1:1 Raw DIRCON Bridge) ===");
#endif
  Serial.printf("Board: %s (GC9A01 %dx%d + CST816S) rst=%s\n", board::kBoardName,
                board::kDisplayWidth, board::kDisplayHeight, g_reset_reason_str);
  Serial.printf("Free heap at boot: %u bytes\n", ESP.getFreeHeap());

  display::Init();
  ui::ShowSplash();
  g_splash_policy.Start(millis());
  display::Tick();

  ui::Init();
  g_sleep_policy.Init(millis());
  g_last_seen_touch_ms = display::LastTouchMs();

#if BIKEBRIDGE_MOCK_MODE
  g_mock_trainer.PopulateGattTable(g_gatt_table);
  dircon::GattTable mdns_services;
  mdns_services.AddService(dircon::uuids::kServiceFtms);
  mdns_services.AddService(dircon::uuids::kServiceHrs);
  dircon::FormatBleServiceUuids(mdns_services, dircon::MdnsUuidFormat::kShort16Bit, g_mdns_uuids_txt,
                                sizeof(g_mdns_uuids_txt));
#else
  g_ble_central.Begin();
  g_ble_central.ConsumeGattChanged(g_mdns_uuids_txt, sizeof(g_mdns_uuids_txt));
#endif

  // Load Wi-Fi credentials exclusively from NVS ("bb_wifi"); enter Captive Portal if unset.
  core::WifiCredentials creds{};
  const bool has_creds = net::LoadWifiCredentials(creds);
  g_wifi_policy.Init(millis(), has_creds);
  if (has_creds) {
    net::InitWifi(creds.ssid, creds.password);
  } else {
    Serial.println("[net] No saved Wi-Fi in NVS; starting Captive Portal");
    EnterCaptivePortal();
  }

  Serial.printf("[mem] After init: free_heap=%u min_heap=%u\n", ESP.getFreeHeap(),
                ESP.getMinFreeHeap());
  RefreshUi();
  display::Tick();
}

void loop() {
  const uint32_t now = millis();

  bool wifi_connected = false;
  if (portal::IsActive()) {
    portal::Poll();
    const portal::PortalResult res = portal::ConsumeResult();
    if (res == portal::PortalResult::kSaved) {
      Serial.println("[portal] Credentials saved; restarting cleanly...");
      portal::Stop();
      delay(100);
      ESP.restart();
    } else if (res == portal::PortalResult::kCleared) {
      g_wifi_policy.Init(now, false);
      g_force_ui_refresh = true;
    } else if (res == portal::PortalResult::kCancelled) {
      if (g_wifi_policy.ExitPortal(now)) {
        LeaveCaptivePortalToSta();
      }
    } else {
      g_wifi_policy.Evaluate(now, false);
      if (!g_wifi_policy.IsPortalActive()) {
        Serial.println("[portal] Auto-retrying saved STA Wi-Fi...");
        LeaveCaptivePortalToSta();
      }
    }
  } else {
    net::PollWifi();
    wifi_connected = net::IsWifiConnected();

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
      g_force_ui_refresh = true;
    } else if (!wifi_connected && g_was_wifi_connected) {
      Serial.println("[net] Wi-Fi link lost");
      net::StopMdns();
      g_force_ui_refresh = true;
    }
    g_was_wifi_connected = wifi_connected;

    g_wifi_policy.Evaluate(now, wifi_connected);
    if (g_wifi_policy.IsPortalActive()) {
      Serial.println("[net] Boot Wi-Fi timeout; launching Captive Portal");
      EnterCaptivePortal();
    }
  }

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

  if (g_ble_central.ConsumeGattChanged(g_mdns_uuids_txt, sizeof(g_mdns_uuids_txt))) {
    if (wifi_connected && net::IsMdnsRunning()) {
      net::UpdateMdnsServiceUuids(g_mdns_uuids_txt);
    }
    g_force_ui_refresh = true;
  }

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

  if (wifi_connected) {
    PollDiagServer();
  }
  g_controller.ExpireStale(now);
#endif

  HandleUiActions(now);

  if (g_force_ui_refresh || (now - g_last_ui_ms >= kUiRefreshIntervalMs)) {
    g_last_ui_ms = now;
    g_force_ui_refresh = false;
    RefreshUi();
  }

  // Suppress touch callbacks while asleep or within the post-wake guard window.
  const bool suppress_touch =
      !display::IsAwake() || g_sleep_policy.ShouldSuppressTouchAction(now);
  ui::SetSuppressInput(suppress_touch);
  display::Tick();

  const int8_t hw_swipe = display::ConsumeSwipeGesture();
  if (g_splash_policy.IsActive()) {
    if (ui::ConsumeSplashDismissRequest() || hw_swipe != 0) {
      g_splash_policy.RequestDismiss();
    }
    if (g_splash_policy.PollShouldDismiss(millis())) {
      const core::ScreenId target =
          portal::IsActive() ? core::ScreenId::kStatus : core::ScreenId::kDashboard;
      ui::DismissSplash(target);
      g_force_ui_refresh = true;
    }
  } else if (!suppress_touch && hw_swipe != 0) {
    if (hw_swipe > 0) {
      ui::NavigateNext();
    } else {
      ui::NavigatePrev();
    }
  }

  const uint32_t after_tick_ms = millis();
  const uint32_t touch_ms = display::LastTouchMs();
  if (touch_ms != g_last_seen_touch_ms) {
    g_last_seen_touch_ms = touch_ms;
    if (g_sleep_policy.OnTouch(after_tick_ms)) {
      display::Wake();
    }
  }

  const bool should_be_awake = g_sleep_policy.Evaluate(after_tick_ms, IsActiveRide());
  if (should_be_awake && !display::IsAwake()) {
    display::Wake();
  } else if (!should_be_awake && display::IsAwake()) {
    display::Sleep();
  }

  delay(kLoopDelayMs);
}
