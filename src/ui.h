#pragma once

#include <cstdint>

#include "bridge_core/bridge_state.h"
#include "bridge_core/gatt_mirror.h"
#include "bridge_core/ui_model.h"

namespace bikebridge::ui {

enum class ActionType : uint8_t {
  kNone = 0,
  kSelectTrainer,
  kSelectHr,
  kAutoTrainer,
  kAutoHr,
  kRescan,
  kDumpDiag,
  kToggleBridgeMode,
  kToggleWifiPortal,
};

struct UiAction {
  ActionType type = ActionType::kNone;
  char mac[core::BleDeviceInfo::kMacCap] = "";
  char name[core::BleDeviceInfo::kNameCap] = "";
};

struct UiSnapshot {
  core::BridgeState state = core::BridgeState::kIdle;

  bool has_power = false;
  int16_t power_watts = 0;
  bool has_cadence = false;
  uint16_t cadence_rpm = 0;
  bool has_hr = false;
  uint16_t heart_rate_bpm = 0;

  bool wifi_connected = false;
  bool wifi_portal_active = false;
  bool dircon_ready = false;
  bool dircon_client_connected = false;
  uint32_t rx_frames = 0;
  uint32_t tx_frames = 0;
  uint32_t free_heap_bytes = 0;
  char ip_text[28] = "";

  bool ble_scanning = false;
  core::BridgeMode bridge_mode = core::BridgeMode::kRawPassthrough;
  bool trainer_connected = false;
  bool hr_connected = false;
  char trainer_protocol[8] = "";
  char trainer_name[32] = "";
  char hr_name[32] = "";
  char connected_trainer_mac[core::BleDeviceInfo::kMacCap] = "";
  char connected_hr_mac[core::BleDeviceInfo::kMacCap] = "";
  char preferred_trainer_mac[core::BleDeviceInfo::kMacCap] = "";
  char preferred_hr_mac[core::BleDeviceInfo::kMacCap] = "";

  core::BleDeviceList trainers{};
  core::BleDeviceList hrs{};
};

// Shows the Flash-resident Chainlink Signal boot splash screen immediately after display::Init().
void ShowSplash();

// Fades smoothly from the boot splash into the target screen and auto-deletes the splash object.
void DismissSplash(core::ScreenId target = core::ScreenId::kDashboard);

// Returns true while the boot splash screen is currently visible.
bool IsSplashActive();

// Returns true once if the user tapped the splash screen to skip it early.
bool ConsumeSplashDismissRequest();

// Creates all 4 round-display LVGL screens (loads Screen 0 unless splash is currently active).
void Init();

// Updates all 4 screens from the latest bridge snapshot (safe to call at 2 Hz).
void Update(const UiSnapshot& snapshot);

// Enables/disables ignoring touch events during wake-tap suppression windows.
void SetSuppressInput(bool suppress);

// Pops the next deferred user action (if any) for execution on loop().
bool PopAction(UiAction& out);

// Navigates to the next, previous, or specific screen.
void NavigateNext();
void NavigatePrev();
void ShowScreen(core::ScreenId target);

// Returns the currently visible screen.
core::ScreenId CurrentScreen();

}  // namespace bikebridge::ui
