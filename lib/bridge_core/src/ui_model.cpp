#include "bridge_core/ui_model.h"

#include <cstring>

namespace bikebridge::core {
namespace {

char ToLowerAscii(char c) {
  return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

void CopyCString(char* dst, std::size_t cap, const char* src, bool lowercase) {
  if (cap == 0) {
    return;
  }
  if (src == nullptr) {
    dst[0] = '\0';
    return;
  }
  std::size_t i = 0;
  while (i + 1 < cap && src[i] != '\0') {
    dst[i] = lowercase ? ToLowerAscii(src[i]) : src[i];
    ++i;
  }
  dst[i] = '\0';
}

}  // namespace

PowerZone ClassifyPowerZone(int16_t watts) {
  if (watts < 100) {
    return PowerZone::kRecovery;
  }
  if (watts < 175) {
    return PowerZone::kEndurance;
  }
  if (watts < 230) {
    return PowerZone::kTempo;
  }
  if (watts < 300) {
    return PowerZone::kThreshold;
  }
  return PowerZone::kVo2Max;
}

uint8_t PowerArcPercent(int16_t watts, int16_t max_watts) {
  if (watts <= 0 || max_watts <= 0) {
    return 0;
  }
  if (watts >= max_watts) {
    return 100;
  }
  return static_cast<uint8_t>((static_cast<int32_t>(watts) * 100) /
                              static_cast<int32_t>(max_watts));
}

bool MacEqualsIgnoreCase(const char* a, const char* b) {
  if (a == nullptr || b == nullptr) {
    return false;
  }
  std::size_t i = 0;
  while (a[i] != '\0' && b[i] != '\0') {
    if (ToLowerAscii(a[i]) != ToLowerAscii(b[i])) {
      return false;
    }
    ++i;
  }
  return a[i] == '\0' && b[i] == '\0';
}

void BleDeviceList::Upsert(const char* mac, const char* name, int8_t rssi) {
  if (mac == nullptr || mac[0] == '\0') {
    return;
  }

  for (std::size_t i = 0; i < count_; ++i) {
    if (MacEqualsIgnoreCase(entries_[i].mac, mac)) {
      entries_[i].rssi = rssi;
      if (name != nullptr && name[0] != '\0') {
        CopyCString(entries_[i].name, BleDeviceInfo::kNameCap, name, false);
      }
      SortByRssiDesc();
      return;
    }
  }

  std::size_t target = count_;
  if (count_ < kMaxDevices) {
    ++count_;
  } else {
    // List is sorted descending by RSSI; replace weakest only if new device is stronger.
    if (rssi <= entries_[kMaxDevices - 1].rssi) {
      return;
    }
    target = kMaxDevices - 1;
  }

  CopyCString(entries_[target].mac, BleDeviceInfo::kMacCap, mac, true);
  CopyCString(entries_[target].name, BleDeviceInfo::kNameCap,
              (name != nullptr && name[0] != '\0') ? name : mac, false);
  entries_[target].rssi = rssi;
  SortByRssiDesc();
}

const BleDeviceInfo* BleDeviceList::FindByMac(const char* mac) const {
  if (mac == nullptr || mac[0] == '\0') {
    return nullptr;
  }
  for (std::size_t i = 0; i < count_; ++i) {
    if (MacEqualsIgnoreCase(entries_[i].mac, mac)) {
      return &entries_[i];
    }
  }
  return nullptr;
}

void BleDeviceList::SortByRssiDesc() {
  for (std::size_t i = 1; i < count_; ++i) {
    const BleDeviceInfo key = entries_[i];
    std::size_t j = i;
    while (j > 0 && entries_[j - 1].rssi < key.rssi) {
      entries_[j] = entries_[j - 1];
      --j;
    }
    entries_[j] = key;
  }
}

DisplaySleepPolicy::DisplaySleepPolicy(uint32_t idle_timeout_ms, uint32_t wake_guard_ms)
    : idle_timeout_ms_(idle_timeout_ms), wake_guard_ms_(wake_guard_ms) {}

void DisplaySleepPolicy::Init(uint32_t now_ms) {
  awake_ = true;
  last_activity_ms_ = now_ms;
  wake_guard_active_ = false;
  wake_ms_ = now_ms;
}

bool DisplaySleepPolicy::OnTouch(uint32_t now_ms) {
  last_activity_ms_ = now_ms;
  if (!awake_) {
    awake_ = true;
    wake_guard_active_ = true;
    wake_ms_ = now_ms;
    return true;
  }
  return false;
}

bool DisplaySleepPolicy::ShouldSuppressTouchAction(uint32_t now_ms) const {
  if (!wake_guard_active_) {
    return false;
  }
  return (now_ms - wake_ms_) < wake_guard_ms_;
}

bool DisplaySleepPolicy::Evaluate(uint32_t now_ms, bool is_active_ride) {
  if (wake_guard_active_ && (now_ms - wake_ms_) >= wake_guard_ms_) {
    wake_guard_active_ = false;
  }
  if (is_active_ride) {
    last_activity_ms_ = now_ms;
    awake_ = true;
    return true;
  }
  if (awake_ && idle_timeout_ms_ > 0 && (now_ms - last_activity_ms_) >= idle_timeout_ms_) {
    awake_ = false;
  }
  return awake_;
}

SplashPolicy::SplashPolicy(uint32_t duration_ms) : duration_ms_(duration_ms) {}

void SplashPolicy::Start(uint32_t now_ms) {
  active_ = true;
  dismiss_requested_ = false;
  start_ms_ = now_ms;
}

void SplashPolicy::RequestDismiss() {
  if (active_) {
    dismiss_requested_ = true;
  }
}

bool SplashPolicy::PollShouldDismiss(uint32_t now_ms) {
  if (!active_) {
    return false;
  }
  if (dismiss_requested_ || (now_ms - start_ms_) >= duration_ms_) {
    active_ = false;
    dismiss_requested_ = false;
    return true;
  }
  return false;
}

}  // namespace bikebridge::core
