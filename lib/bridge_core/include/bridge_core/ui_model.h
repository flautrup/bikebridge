#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace bikebridge::core {

inline constexpr int16_t kDefaultGaugeMaxWatts = 500;

enum class ScreenId : uint8_t {
  kDashboard = 0,
  kStatus = 1,
  kTrainerPicker = 2,
  kHrPicker = 3,
  kCount = 4,
};

constexpr ScreenId NextScreen(ScreenId current) {
  return static_cast<ScreenId>((static_cast<uint8_t>(current) + 1U) %
                               static_cast<uint8_t>(ScreenId::kCount));
}

constexpr ScreenId PrevScreen(ScreenId current) {
  const uint8_t count = static_cast<uint8_t>(ScreenId::kCount);
  return static_cast<ScreenId>((static_cast<uint8_t>(current) + count - 1U) % count);
}

enum class PowerZone : uint8_t {
  kRecovery = 0,   // < 100 W
  kEndurance = 1,  // 100..174 W
  kTempo = 2,      // 175..229 W
  kThreshold = 3,  // 230..299 W
  kVo2Max = 4,     // >= 300 W
};

PowerZone ClassifyPowerZone(int16_t watts);
uint8_t PowerArcPercent(int16_t watts, int16_t max_watts = kDefaultGaugeMaxWatts);

struct BleDeviceInfo {
  static constexpr std::size_t kMacCap = 18;   // "aa:bb:cc:dd:ee:ff\0"
  static constexpr std::size_t kNameCap = 24;  // Truncated display name

  char mac[kMacCap] = "";
  char name[kNameCap] = "";
  int8_t rssi = -127;
};

// Case-insensitive MAC string comparison helper.
bool MacEqualsIgnoreCase(const char* a, const char* b);

// Fixed-capacity RSSI-sorted BLE discovered device list (zero dynamic allocation).
class BleDeviceList {
 public:
  static constexpr std::size_t kMaxDevices = 6;

  void Clear() { count_ = 0; }

  // Inserts or updates a device by MAC address, keeping entries sorted by descending RSSI.
  void Upsert(const char* mac, const char* name, int8_t rssi);

  std::size_t Count() const { return count_; }
  const BleDeviceInfo& At(std::size_t index) const { return entries_[index]; }
  const BleDeviceInfo* FindByMac(const char* mac) const;

 private:
  void SortByRssiDesc();

  std::array<BleDeviceInfo, kMaxDevices> entries_{};
  std::size_t count_ = 0;
};

// Pure-C++ idle backlight sleep/wake policy with wake-tap suppression.
class DisplaySleepPolicy {
 public:
  static constexpr uint32_t kDefaultIdleTimeoutMs = 120000;  // 120 seconds
  static constexpr uint32_t kDefaultWakeGuardMs = 400;

  explicit DisplaySleepPolicy(uint32_t idle_timeout_ms = kDefaultIdleTimeoutMs,
                              uint32_t wake_guard_ms = kDefaultWakeGuardMs);

  void Init(uint32_t now_ms);

  // Records a touch event. Returns true if the touch woke the display from sleep.
  bool OnTouch(uint32_t now_ms);

  // Returns true during the brief guard window after a wake tap so accidental button presses
  // are swallowed.
  bool ShouldSuppressTouchAction(uint32_t now_ms) const;

  // Evaluates whether the display should be awake given active-ride status (Zwift connected or
  // pedaling power > 0). Returns current awake state after evaluation.
  bool Evaluate(uint32_t now_ms, bool is_active_ride);

  bool IsAwake() const { return awake_; }

 private:
  uint32_t idle_timeout_ms_;
  uint32_t wake_guard_ms_;
  bool awake_ = true;
  uint32_t last_activity_ms_ = 0;
  bool wake_guard_active_ = false;
  uint32_t wake_ms_ = 0;
};

// Pure-C++ non-blocking boot splash lifecycle policy (timeout + early tap-to-dismiss).
class SplashPolicy {
 public:
  static constexpr uint32_t kDefaultDurationMs = 2000;

  explicit SplashPolicy(uint32_t duration_ms = kDefaultDurationMs);

  void Start(uint32_t now_ms);
  void RequestDismiss();
  bool IsActive() const { return active_; }

  // Returns true once on the exact poll when the splash should transition away.
  bool PollShouldDismiss(uint32_t now_ms);

 private:
  uint32_t duration_ms_;
  bool active_ = false;
  bool dismiss_requested_ = false;
  uint32_t start_ms_ = 0;
};

}  // namespace bikebridge::core
