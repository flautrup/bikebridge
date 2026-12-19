#include "ble_central.h"

#include <Arduino.h>
#include <Preferences.h>

#include <cstdarg>
#include <cstdio>
#include <cstring>

#include "bridge_core/bridge_controller.h"

namespace bikebridge::ble {
namespace {

constexpr uint16_t kUuidFtms16 = 0x1826;
constexpr uint16_t kUuidCps16 = 0x1818;
constexpr uint16_t kUuidHrs16 = 0x180D;
constexpr char kUuidTacxFec[] = "6E40FEC1-B5A3-F393-E0A9-E50E24DCCA9E";
constexpr char kUuidTacxFecNotifyStr[] = "6E40FEC2-B5A3-F393-E0A9-E50E24DCCA9E";
constexpr char kUuidTacxFecWriteStr[] = "6E40FEC3-B5A3-F393-E0A9-E50E24DCCA9E";

constexpr uint8_t kFlagFtms = 0x01;
constexpr uint8_t kFlagTacx = 0x02;
constexpr uint8_t kFlagCps = 0x04;
constexpr uint8_t kFlagHrs = 0x08;

constexpr uint32_t kScanDurationSec = 4;
constexpr uint32_t kScanPeriodMs = 10000;
constexpr uint16_t kScanIntervalMs = 160;
constexpr uint16_t kScanWindowMs = 48;  // ~30% duty cycle for Wi-Fi coexistence
constexpr uint8_t kConnectTimeoutSec = 5;
constexpr uint32_t kFailedConnectCooldownMs = 30000;
constexpr uint32_t kNvsSaveThrottleMs = 3000;
constexpr char kNvsNamespace[] = "bb_diag";
constexpr char kNvsKeyBleLog[] = "ble_log";
constexpr char kNvsCfgNamespace[] = "bb_cfg";
constexpr char kNvsKeyPrefTrainer[] = "pref_trainer";
constexpr char kNvsKeyPrefHr[] = "pref_hr";
constexpr char kNvsKeyBridgeMode[] = "bridge_mode";

void CopyTruncated(char* dst, std::size_t dst_cap, const char* src, const char* fallback) {
  if (dst_cap == 0) {
    return;
  }
  const char* text = (src != nullptr && src[0] != '\0') ? src : fallback;
  std::size_t i = 0;
  while (i + 1 < dst_cap && text[i] != '\0') {
    dst[i] = text[i];
    ++i;
  }
  dst[i] = '\0';
}

bool ContainsCaseInsensitive(const std::string& haystack, const char* needle) {
  if (needle == nullptr || needle[0] == '\0') {
    return false;
  }
  const std::size_t needle_len = std::strlen(needle);
  if (haystack.size() < needle_len) {
    return false;
  }
  for (std::size_t i = 0; i + needle_len <= haystack.size(); ++i) {
    bool match = true;
    for (std::size_t j = 0; j < needle_len; ++j) {
      char a = haystack[i + j];
      char b = needle[j];
      if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
      if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
      if (a != b) {
        match = false;
        break;
      }
    }
    if (match) {
      return true;
    }
  }
  return false;
}

bool ShouldPreReadService(const dircon::Uuid128& svc_uuid) {
  using namespace bikebridge::dircon::uuids;
  return svc_uuid == kServiceDis || svc_uuid == kServiceBas || svc_uuid == kServiceFtms ||
         svc_uuid == kServiceCps || svc_uuid == kServiceCscs || svc_uuid == kServiceHrs;
}

bool ShouldMirrorHrService(const dircon::Uuid128& svc_uuid) {
  using namespace bikebridge::dircon::uuids;
  return svc_uuid == kServiceHrs || svc_uuid == kServiceBas || svc_uuid == kServiceDis;
}

void ScanCompleteThunk(NimBLEScanResults results) {
  (void)results;
  NimBLEDevice::getScan()->clearResults();
}

}  // namespace

class BleCentral::ScanCallbacks : public NimBLEAdvertisedDeviceCallbacks {
 public:
  explicit ScanCallbacks(BleCentral& owner) : owner_(owner) {}

  void onResult(NimBLEAdvertisedDevice* advertised_device) override {
    owner_.OnAdvertisedDevice(advertised_device);
  }

 private:
  BleCentral& owner_;
};

class BleCentral::ClientCallbacks : public NimBLEClientCallbacks {
 public:
  explicit ClientCallbacks(BleCentral& owner) : owner_(owner) {}

  void onConnect(NimBLEClient* client) override { (void)client; }

  void onDisconnect(NimBLEClient* client) override { owner_.OnClientDisconnected(client); }

 private:
  BleCentral& owner_;
};

BleCentral::BleCentral(dircon::GattTable& gatt_table) : gatt_table_(gatt_table) {}

void BleCentral::Begin() {
  LoadPreviousBootLog();
  LoadConfigFromNvs();
  RebuildGattTable();

  NimBLEDevice::init("BikeBridge");
  NimBLEDevice::setPower(ESP_PWR_LVL_P9);

  NimBLEScan* scan = NimBLEDevice::getScan();
  static ScanCallbacks scan_callbacks(*this);
  scan->setAdvertisedDeviceCallbacks(&scan_callbacks, false);
  scan->setActiveScan(true);
  scan->setInterval(kScanIntervalMs);
  scan->setWindow(kScanWindowMs);
  scan->setDuplicateFilter(true);
  scan->setMaxResults(0);

  AppendDiag("NimBLE ready (mode=%s)", core::BridgeModeName(bridge_mode_));
}

void BleCentral::LoadPreviousBootLog() {
  Preferences prefs;
  if (prefs.begin(kNvsNamespace, true)) {
    const std::size_t n = prefs.getString(kNvsKeyBleLog, prev_boot_log_, sizeof(prev_boot_log_));
    prefs.end();
    if (n > 0) {
      Serial.println("=== Previous Boot BLE Log (NVS) ===");
      Serial.print(prev_boot_log_);
      Serial.println("===================================");
    }
  }
}

void BleCentral::PersistDiagLogIfDue(uint32_t now_ms, bool force) {
  if (!diag_dirty_) {
    return;
  }
  if (!force && (now_ms - last_nvs_save_ms_ < kNvsSaveThrottleMs)) {
    return;
  }
  static char buf[sizeof(prev_boot_log_)];
  const std::size_t n = FormatDiagLog(buf, sizeof(buf));
  if (n == 0) {
    diag_dirty_ = false;
    return;
  }
  Preferences prefs;
  if (prefs.begin(kNvsNamespace, false)) {
    prefs.putString(kNvsKeyBleLog, buf);
    prefs.end();
    diag_dirty_ = false;
    last_nvs_save_ms_ = now_ms;
  }
}

void BleCentral::AppendDiag(const char* fmt, ...) {
  char line[kDiagLineCap];
  va_list args;
  va_start(args, fmt);
  std::vsnprintf(line, sizeof(line), fmt, args);
  va_end(args);

  Serial.printf("[ble] %s\n", line);

  const std::size_t idx = (diag_head_ + diag_count_) % kDiagLogLines;
  std::snprintf(diag_lines_[idx].data(), kDiagLineCap, "%s", line);
  if (diag_count_ == kDiagLogLines) {
    diag_head_ = (diag_head_ + 1) % kDiagLogLines;
  } else {
    ++diag_count_;
  }
  diag_dirty_ = true;
}

std::size_t BleCentral::FormatDiagLog(char* out, std::size_t out_cap) {
  if (out == nullptr || out_cap == 0) {
    return 0;
  }
  std::size_t pos = 0;
  out[0] = '\0';
  for (std::size_t i = 0; i < diag_count_; ++i) {
    const char* line = diag_lines_[(diag_head_ + i) % kDiagLogLines].data();
    const int n = std::snprintf(out + pos, out_cap - pos, "%s\n", line);
    if (n <= 0 || pos + static_cast<std::size_t>(n) >= out_cap) {
      break;
    }
    pos += static_cast<std::size_t>(n);
  }
  return pos;
}

bool BleCentral::IsInCooldownLocked(const NimBLEAddress& addr, uint32_t now_ms) const {
  for (const auto& entry : cooldowns_) {
    if (entry.active && entry.addr == addr &&
        static_cast<int32_t>(entry.expires_ms - now_ms) > 0) {
      return true;
    }
  }
  return false;
}

void BleCentral::AddCooldown(const NimBLEAddress& addr, uint32_t duration_ms) {
  const uint32_t expires = millis() + duration_ms;
  portENTER_CRITICAL(&mux_);
  std::size_t slot = 0;
  bool found = false;
  for (std::size_t i = 0; i < cooldowns_.size(); ++i) {
    if (cooldowns_[i].active && cooldowns_[i].addr == addr) {
      slot = i;
      found = true;
      break;
    }
    if (!cooldowns_[i].active) {
      slot = i;
      found = true;
    }
  }
  if (!found) {
    slot = 0;
  }
  cooldowns_[slot].active = true;
  cooldowns_[slot].addr = addr;
  cooldowns_[slot].expires_ms = expires;
  portEXIT_CRITICAL(&mux_);
}

void BleCentral::FormatMac(const NimBLEAddress& addr, char out[core::BleDeviceInfo::kMacCap]) {
  const uint8_t* b = addr.getNative();
  std::snprintf(out, core::BleDeviceInfo::kMacCap, "%02x:%02x:%02x:%02x:%02x:%02x", b[5], b[4],
                b[3], b[2], b[1], b[0]);
}

void BleCentral::LoadConfigFromNvs() {
  Preferences prefs;
  if (prefs.begin(kNvsCfgNamespace, true)) {
    char t_buf[core::BleDeviceInfo::kMacCap] = "";
    char h_buf[core::BleDeviceInfo::kMacCap] = "";
    prefs.getString(kNvsKeyPrefTrainer, t_buf, sizeof(t_buf));
    prefs.getString(kNvsKeyPrefHr, h_buf, sizeof(h_buf));
    const uint8_t saved_mode =
        prefs.getUChar(kNvsKeyBridgeMode, static_cast<uint8_t>(core::BridgeMode::kRawPassthrough));
    prefs.end();

    bridge_mode_ = (saved_mode == static_cast<uint8_t>(core::BridgeMode::kFtmsTranslated))
                       ? core::BridgeMode::kFtmsTranslated
                       : core::BridgeMode::kRawPassthrough;

    portENTER_CRITICAL(&mux_);
    CopyTruncated(preferred_trainer_mac_, sizeof(preferred_trainer_mac_), t_buf, "");
    CopyTruncated(preferred_hr_mac_, sizeof(preferred_hr_mac_), h_buf, "");
    portEXIT_CRITICAL(&mux_);

    if (preferred_trainer_mac_[0] != '\0') {
      AppendDiag("Pref trainer: %s", preferred_trainer_mac_);
    }
    if (preferred_hr_mac_[0] != '\0') {
      AppendDiag("Pref HR: %s", preferred_hr_mac_);
    }
  }
}

void BleCentral::SavePreferredMac(const char* key, const char* mac) {
  Preferences prefs;
  if (prefs.begin(kNvsCfgNamespace, false)) {
    if (mac != nullptr && mac[0] != '\0') {
      prefs.putString(key, mac);
    } else {
      prefs.remove(key);
    }
    prefs.end();
  }
}

void BleCentral::SaveBridgeModeToNvs(core::BridgeMode mode) {
  Preferences prefs;
  if (prefs.begin(kNvsCfgNamespace, false)) {
    prefs.putUChar(kNvsKeyBridgeMode, static_cast<uint8_t>(mode));
    prefs.end();
  }
}

void BleCentral::SetBridgeMode(core::BridgeMode mode) {
  if (mode == bridge_mode_) {
    return;
  }
  bridge_mode_ = mode;
  SaveBridgeModeToNvs(mode);
  AppendDiag("Bridge mode -> %s", core::BridgeModeName(mode));

  // Disconnect both peripherals so they cleanly re-discover/re-subscribe in the new mode.
  if (trainer_connected_ && trainer_client_ != nullptr) {
    trainer_client_->disconnect();
  }
  if (hr_connected_ && hr_client_ != nullptr) {
    hr_client_->disconnect();
  }
  trainer_connected_ = false;
  trainer_protocol_ = TrainerProtocol::kNone;
  trainer_has_virtual_shift_ = false;
  trainer_cp_char_ = nullptr;
  trainer_fec_write_char_ = nullptr;
  tacx_fec_.Reset();
  trainer_profile_.Clear();
  trainer_binding_count_ = 0;
  trainer_name_[0] = '\0';
  trainer_mac_[0] = '\0';

  hr_connected_ = false;
  hr_profile_.Clear();
  hr_binding_count_ = 0;
  hr_name_[0] = '\0';
  hr_mac_[0] = '\0';

  portENTER_CRITICAL(&mux_);
  trainer_disconnected_pending_ = false;
  hr_disconnected_pending_ = false;
  has_trainer_candidate_ = false;
  has_hr_candidate_ = false;
  queue_.Clear();
  portEXIT_CRITICAL(&mux_);

  ClearCooldowns();
  RebuildGattTable();
  first_scan_done_ = false;
  PersistDiagLogIfDue(millis(), true);
}

void BleCentral::ToggleBridgeMode() {
  SetBridgeMode(bridge_mode_ == core::BridgeMode::kRawPassthrough
                    ? core::BridgeMode::kFtmsTranslated
                    : core::BridgeMode::kRawPassthrough);
}

bool BleCentral::ConsumeGattChanged(char* out_mdns_uuids, std::size_t out_mdns_cap) {
  if (!gatt_changed_) {
    return false;
  }
  gatt_changed_ = false;
  if (out_mdns_uuids != nullptr && out_mdns_cap > 0) {
    CopyTruncated(out_mdns_uuids, out_mdns_cap, current_mdns_uuids_, "");
  }
  return true;
}

void BleCentral::RebuildGattTable() {
  if (bridge_mode_ == core::BridgeMode::kFtmsTranslated) {
    gatt_table_.Clear();
    core::BridgeController{}.PopulateDefaultGattTable(gatt_table_);
    std::snprintf(current_mdns_uuids_, sizeof(current_mdns_uuids_), "1826,180d");
  } else {
    core::BuildMirroredGattTable(trainer_profile_, hr_profile_, gatt_table_, current_mdns_uuids_,
                                 sizeof(current_mdns_uuids_));
  }
  gatt_changed_ = true;
}

void BleCentral::ClearCooldowns() {
  portENTER_CRITICAL(&mux_);
  for (auto& entry : cooldowns_) {
    entry.active = false;
  }
  portEXIT_CRITICAL(&mux_);
}

void BleCentral::CacheAddressLocked(const char* mac, const NimBLEAddress& addr) {
  std::size_t free_slot = addr_cache_.size();
  for (std::size_t i = 0; i < addr_cache_.size(); ++i) {
    if (addr_cache_[i].valid && core::MacEqualsIgnoreCase(addr_cache_[i].mac, mac)) {
      addr_cache_[i].addr = addr;
      return;
    }
    if (!addr_cache_[i].valid && free_slot == addr_cache_.size()) {
      free_slot = i;
    }
  }
  const std::size_t slot = (free_slot < addr_cache_.size()) ? free_slot : 0;
  addr_cache_[slot].valid = true;
  CopyTruncated(addr_cache_[slot].mac, sizeof(addr_cache_[slot].mac), mac, "");
  addr_cache_[slot].addr = addr;
}

bool BleCentral::LookupCachedAddressLocked(const char* mac, NimBLEAddress& out_addr) const {
  for (const auto& entry : addr_cache_) {
    if (entry.valid && core::MacEqualsIgnoreCase(entry.mac, mac)) {
      out_addr = entry.addr;
      return true;
    }
  }
  return false;
}

void BleCentral::CopyDiscoveredTrainers(core::BleDeviceList& out) {
  portENTER_CRITICAL(&mux_);
  out = discovered_trainers_;
  portEXIT_CRITICAL(&mux_);
}

void BleCentral::CopyDiscoveredHrs(core::BleDeviceList& out) {
  portENTER_CRITICAL(&mux_);
  out = discovered_hrs_;
  portEXIT_CRITICAL(&mux_);
}

void BleCentral::SelectTrainer(const char* mac, const char* name) {
  if (mac == nullptr || mac[0] == '\0') {
    return;
  }
  SavePreferredMac(kNvsKeyPrefTrainer, mac);
  ClearCooldowns();

  portENTER_CRITICAL(&mux_);
  CopyTruncated(preferred_trainer_mac_, sizeof(preferred_trainer_mac_), mac, "");
  portEXIT_CRITICAL(&mux_);

  if (trainer_connected_ && core::MacEqualsIgnoreCase(trainer_mac_, mac)) {
    AppendDiag("Trainer locked: %s", mac);
    return;
  }

  if (trainer_connected_ && trainer_client_ != nullptr) {
    AppendDiag("Switching trainer -> %s", mac);
    trainer_client_->disconnect();
    trainer_connected_ = false;
    trainer_protocol_ = TrainerProtocol::kNone;
    trainer_has_virtual_shift_ = false;
    trainer_cp_char_ = nullptr;
    trainer_fec_write_char_ = nullptr;
    tacx_fec_.Reset();
    trainer_profile_.Clear();
    trainer_binding_count_ = 0;
    trainer_name_[0] = '\0';
    trainer_mac_[0] = '\0';
    if (bridge_mode_ == core::BridgeMode::kRawPassthrough) {
      RebuildGattTable();
    }
    portENTER_CRITICAL(&mux_);
    trainer_disconnected_pending_ = false;
    portEXIT_CRITICAL(&mux_);
  } else {
    AppendDiag("Trainer selected: %s", mac);
  }

  NimBLEAddress cached_addr{};
  bool have_cached = false;
  portENTER_CRITICAL(&mux_);
  have_cached = LookupCachedAddressLocked(mac, cached_addr);
  if (have_cached) {
    trainer_candidate_addr_ = cached_addr;
    CopyTruncated(trainer_candidate_name_, sizeof(trainer_candidate_name_), name, "FTMS Trainer");
    has_trainer_candidate_ = true;
  } else {
    has_trainer_candidate_ = false;
  }
  manual_scan_active_ = false;
  portEXIT_CRITICAL(&mux_);

  if (have_cached) {
    if (NimBLEDevice::getScan()->isScanning()) {
      NimBLEDevice::getScan()->stop();
      scanning_ = false;
    }
  } else {
    first_scan_done_ = false;
  }
}

void BleCentral::SelectHr(const char* mac, const char* name) {
  if (mac == nullptr || mac[0] == '\0') {
    return;
  }
  SavePreferredMac(kNvsKeyPrefHr, mac);
  ClearCooldowns();

  portENTER_CRITICAL(&mux_);
  CopyTruncated(preferred_hr_mac_, sizeof(preferred_hr_mac_), mac, "");
  portEXIT_CRITICAL(&mux_);

  if (hr_connected_ && core::MacEqualsIgnoreCase(hr_mac_, mac)) {
    AppendDiag("HR locked: %s", mac);
    return;
  }

  if (hr_connected_ && hr_client_ != nullptr) {
    AppendDiag("Switching HR -> %s", mac);
    hr_client_->disconnect();
    hr_connected_ = false;
    hr_profile_.Clear();
    hr_binding_count_ = 0;
    hr_name_[0] = '\0';
    hr_mac_[0] = '\0';
    if (bridge_mode_ == core::BridgeMode::kRawPassthrough) {
      RebuildGattTable();
    }
    portENTER_CRITICAL(&mux_);
    hr_disconnected_pending_ = false;
    portEXIT_CRITICAL(&mux_);
  } else {
    AppendDiag("HR selected: %s", mac);
  }

  NimBLEAddress cached_addr{};
  bool have_cached = false;
  portENTER_CRITICAL(&mux_);
  have_cached = LookupCachedAddressLocked(mac, cached_addr);
  if (have_cached) {
    hr_candidate_addr_ = cached_addr;
    CopyTruncated(hr_candidate_name_, sizeof(hr_candidate_name_), name, "HR Monitor");
    has_hr_candidate_ = true;
  } else {
    has_hr_candidate_ = false;
  }
  manual_scan_active_ = false;
  portEXIT_CRITICAL(&mux_);

  if (have_cached) {
    if (NimBLEDevice::getScan()->isScanning()) {
      NimBLEDevice::getScan()->stop();
      scanning_ = false;
    }
  } else {
    first_scan_done_ = false;
  }
}

void BleCentral::ClearPreferredTrainer() {
  SavePreferredMac(kNvsKeyPrefTrainer, "");
  portENTER_CRITICAL(&mux_);
  preferred_trainer_mac_[0] = '\0';
  portEXIT_CRITICAL(&mux_);
  ClearCooldowns();
  AppendDiag("Trainer pref -> Auto");
  if (!trainer_connected_) {
    first_scan_done_ = false;
  }
}

void BleCentral::ClearPreferredHr() {
  SavePreferredMac(kNvsKeyPrefHr, "");
  portENTER_CRITICAL(&mux_);
  preferred_hr_mac_[0] = '\0';
  portEXIT_CRITICAL(&mux_);
  ClearCooldowns();
  AppendDiag("HR pref -> Auto");
  if (!hr_connected_) {
    first_scan_done_ = false;
  }
}

void BleCentral::TriggerRescan() {
  ClearCooldowns();
  portENTER_CRITICAL(&mux_);
  discovered_trainers_.Clear();
  discovered_hrs_.Clear();
  if (trainer_connected_ && trainer_mac_[0] != '\0') {
    discovered_trainers_.Upsert(trainer_mac_, trainer_name_, -40);
  }
  if (hr_connected_ && hr_mac_[0] != '\0') {
    discovered_hrs_.Upsert(hr_mac_, hr_name_, -40);
  }
  portEXIT_CRITICAL(&mux_);

  manual_scan_requested_ = true;
  if (NimBLEDevice::getScan()->isScanning()) {
    NimBLEDevice::getScan()->stop();
    scanning_ = false;
  }
  AppendDiag("Rescan requested");
}

void BleCentral::OnAdvertisedDevice(NimBLEAdvertisedDevice* device) {
  // Runs on NimBLE host task: NO Serial.printf or blocking calls here!
  if (device == nullptr) {
    return;
  }

  const NimBLEUUID ftms_uuid(kUuidFtms16);
  const NimBLEUUID cps_uuid(kUuidCps16);
  const NimBLEUUID tacx_fec_uuid(kUuidTacxFec);
  const NimBLEUUID hrs_uuid(kUuidHrs16);

  const std::string dev_name = device->getName();
  const bool adv_ftms = device->isAdvertisingService(ftms_uuid);
  const bool adv_tacx = device->isAdvertisingService(tacx_fec_uuid);
  const bool adv_cps = device->isAdvertisingService(cps_uuid);
  const bool name_tacx = ContainsCaseInsensitive(dev_name, "tacx");
  const bool is_trainer = adv_ftms || adv_tacx || adv_cps || name_tacx;
  const bool is_hrs = device->isAdvertisingService(hrs_uuid);

  if (!is_trainer && !is_hrs) {
    return;
  }

  const uint8_t flags = (adv_ftms ? kFlagFtms : 0) | (adv_tacx ? kFlagTacx : 0) |
                        (adv_cps ? kFlagCps : 0) | (is_hrs ? kFlagHrs : 0);
  const NimBLEAddress addr = device->getAddress();
  char mac[core::BleDeviceInfo::kMacCap] = "";
  FormatMac(addr, mac);
  const int rssi_raw = device->getRSSI();
  const int8_t rssi = static_cast<int8_t>(rssi_raw < -127 ? -127 : (rssi_raw > 0 ? 0 : rssi_raw));
  const uint32_t now_ms = millis();

  bool stop_scan_now = false;
  portENTER_CRITICAL(&mux_);

  CacheAddressLocked(mac, addr);
  if (is_trainer) {
    discovered_trainers_.Upsert(mac, dev_name.c_str(), rssi);
  }
  if (is_hrs) {
    discovered_hrs_.Upsert(mac, dev_name.c_str(), rssi);
  }

  for (auto& s : seen_devices_) {
    if (!s.valid || s.addr == addr) {
      s.valid = true;
      s.addr = addr;
      CopyTruncated(s.name, sizeof(s.name), dev_name.c_str(), "<unnamed>");
      s.rssi = rssi_raw;
      s.flags |= flags;
      break;
    }
  }

  const bool cooled_down = IsInCooldownLocked(addr, now_ms);
  if (!cooled_down) {
    const bool trainer_pref_ok =
        (preferred_trainer_mac_[0] == '\0') ||
        core::MacEqualsIgnoreCase(mac, preferred_trainer_mac_);
    if (is_trainer && trainer_pref_ok && !trainer_connected_ && !has_trainer_candidate_) {
      trainer_candidate_addr_ = addr;
      CopyTruncated(trainer_candidate_name_, sizeof(trainer_candidate_name_), dev_name.c_str(),
                    "FTMS Trainer");
      has_trainer_candidate_ = true;
    }

    const bool hr_pref_ok =
        (preferred_hr_mac_[0] == '\0') || core::MacEqualsIgnoreCase(mac, preferred_hr_mac_);
    if (is_hrs && hr_pref_ok && !hr_connected_ && !has_hr_candidate_) {
      const bool same_as_trainer =
          (trainer_connected_ && trainer_client_ != nullptr &&
           trainer_client_->getPeerAddress() == addr) ||
          (has_trainer_candidate_ && trainer_candidate_addr_ == addr);
      if (!same_as_trainer) {
        hr_candidate_addr_ = addr;
        CopyTruncated(hr_candidate_name_, sizeof(hr_candidate_name_), dev_name.c_str(),
                      "HR Monitor");
        has_hr_candidate_ = true;
      }
    }
  }

  const bool trainer_ready = trainer_connected_ || has_trainer_candidate_;
  const bool hr_ready = hr_connected_ || has_hr_candidate_;
  stop_scan_now = !manual_scan_active_ && trainer_ready && hr_ready;
  portEXIT_CRITICAL(&mux_);

  if (stop_scan_now) {
    NimBLEDevice::getScan()->stop();
  }
}

void BleCentral::FlushSeenDevicesToDiag() {
  std::array<SeenDevice, 6> snapshot{};
  portENTER_CRITICAL(&mux_);
  snapshot = seen_devices_;
  for (auto& s : seen_devices_) {
    s.valid = false;
  }
  portEXIT_CRITICAL(&mux_);

  for (const auto& s : snapshot) {
    if (s.valid) {
      // Print scan discoveries to Serial only (avoid writing NVS flash every 10 s scan!).
      Serial.printf("[ble] Saw '%s' (%s) rssi=%d f=0x%X\n", s.name, s.addr.toString().c_str(),
                    s.rssi, static_cast<unsigned>(s.flags));
    }
  }
}

void BleCentral::OnClientDisconnected(NimBLEClient* client) {
  portENTER_CRITICAL(&mux_);
  if (client == trainer_client_) {
    trainer_disconnected_pending_ = true;
  } else if (client == hr_client_) {
    hr_disconnected_pending_ = true;
  }
  portEXIT_CRITICAL(&mux_);
}

void BleCentral::EnqueueNotification(NimBLERemoteCharacteristic* chr, const uint8_t* data,
                                     std::size_t len) {
  if (chr == nullptr || data == nullptr || len == 0) {
    return;
  }
  const dircon::Uuid128 uuid = ToDirconUuid(chr->getUUID());
  portENTER_CRITICAL(&mux_);
  queue_.Push(uuid, {data, len});
  portEXIT_CRITICAL(&mux_);
}

bool BleCentral::PopNotification(core::QueuedNotification& out) {
  while (true) {
    core::QueuedNotification raw{};
    portENTER_CRITICAL(&mux_);
    const bool ok = queue_.Pop(raw);
    portEXIT_CRITICAL(&mux_);
    if (!ok) {
      return false;
    }

    // In FTMS Translated mode, rewrite Tacx FE-C (6E40FEC2) -> FTMS Indoor Bike Data (0x2AD2).
    // In RAW 1:1 mode, forward all notifications untouched with original 128-bit UUIDs.
    if (bridge_mode_ == core::BridgeMode::kFtmsTranslated &&
        raw.char_uuid == core::kUuidTacxFecNotify) {
      std::array<uint8_t, core::kIndoorBikeDataBytes> ibd{};
      const std::size_t n =
          tacx_fec_.HandleFecNotification(raw.DataSpan(), {ibd.data(), ibd.size()});
      if (n == core::kIndoorBikeDataBytes) {
        out.char_uuid = dircon::uuids::kCharIndoorBikeData;
        out.length = static_cast<uint8_t>(n);
        std::memcpy(out.data.data(), ibd.data(), n);
        return true;
      }
      continue;
    }

    out = raw;
    return true;
  }
}

const char* BleCentral::TrainerProtocolName() const {
  switch (trainer_protocol_) {
    case TrainerProtocol::kFtms:
      return "FTMS";
    case TrainerProtocol::kTacxFec:
      return "FE-C";
    case TrainerProtocol::kRaw:
      return trainer_has_virtual_shift_ ? "RAW+VS" : "RAW";
    case TrainerProtocol::kNone:
    default:
      return "NONE";
  }
}

dircon::Uuid128 BleCentral::ToDirconUuid(const NimBLEUUID& uuid) {
  const ble_uuid_any_t* native = uuid.getNative();
  if (uuid.bitSize() == 16) {
    return dircon::Uuid128::FromUuid16(native->u16.value);
  }
  if (uuid.bitSize() == 128) {
    std::array<uint8_t, dircon::kUuidSizeBytes> wire{};
    for (std::size_t i = 0; i < dircon::kUuidSizeBytes; ++i) {
      wire[i] = native->u128.value[dircon::kUuidSizeBytes - 1 - i];
    }
    return dircon::Uuid128::FromBytes(wire);
  }
  return dircon::Uuid128{};
}

NimBLERemoteCharacteristic* BleCentral::FindRemoteChar(const dircon::Uuid128& char_uuid) const {
  if (trainer_connected_) {
    for (std::size_t i = 0; i < trainer_binding_count_; ++i) {
      if (trainer_bindings_[i].char_uuid == char_uuid) {
        return trainer_bindings_[i].chr;
      }
    }
  }
  if (hr_connected_) {
    for (std::size_t i = 0; i < hr_binding_count_; ++i) {
      if (hr_bindings_[i].char_uuid == char_uuid) {
        return hr_bindings_[i].chr;
      }
    }
  }
  return nullptr;
}

bool BleCentral::SubscribeRemoteChar(NimBLERemoteCharacteristic* chr, bool enable) {
  if (chr == nullptr) {
    return false;
  }
  if (!enable) {
    return chr->unsubscribe(false);
  }

  auto cb = [this](NimBLERemoteCharacteristic* remote_chr, uint8_t* data, std::size_t len,
                   bool is_notify) {
    (void)is_notify;
    this->EnqueueNotification(remote_chr, data, len);
  };

  if (chr->canNotify()) {
    return chr->subscribe(true, cb, true);
  }
  if (chr->canIndicate()) {
    return chr->subscribe(false, cb, true);
  }
  return false;
}

bool BleCentral::MirrorPeripheralProfile(NimBLEClient* client, bool is_trainer) {
  if (client == nullptr) {
    return false;
  }

  core::MirroredProfile& profile = is_trainer ? trainer_profile_ : hr_profile_;
  profile.Clear();
  if (is_trainer) {
    trainer_binding_count_ = 0;
    trainer_fec_write_char_ = nullptr;
    trainer_has_virtual_shift_ = false;
  } else {
    hr_binding_count_ = 0;
  }

  auto* services = client->getServices(true);
  if (services == nullptr) {
    return false;
  }

  bool has_cycling_service = false;
  bool has_hrs_service = false;

  for (auto* svc : *services) {
    if (svc == nullptr) {
      continue;
    }
    const dircon::Uuid128 svc_uuid = ToDirconUuid(svc->getUUID());
    if (!core::ShouldMirrorService(svc_uuid)) {
      continue;
    }
    if (!is_trainer && !ShouldMirrorHrService(svc_uuid)) {
      continue;
    }

    if (is_trainer) {
      if (svc_uuid == dircon::uuids::kServiceFtms || svc_uuid == core::kUuidTacxFecService ||
          svc_uuid == dircon::uuids::kServiceCps || svc_uuid == dircon::uuids::kServiceCscs) {
        has_cycling_service = true;
      }
      if (svc_uuid == core::kUuidServiceZwiftVirtualShift) {
        trainer_has_virtual_shift_ = true;
      }
    } else if (svc_uuid == dircon::uuids::kServiceHrs) {
      has_hrs_service = true;
    }

    if (!profile.AddService(svc_uuid)) {
      continue;
    }

    auto* chars = svc->getCharacteristics(true);
    if (chars == nullptr) {
      continue;
    }

    for (auto* chr : *chars) {
      if (chr == nullptr) {
        continue;
      }
      const dircon::Uuid128 chr_uuid = ToDirconUuid(chr->getUUID());
      uint8_t dircon_props = 0;
      if (chr->canRead()) dircon_props |= dircon::char_prop::kRead;
      if (chr->canWrite() || chr->canWriteNoResponse()) dircon_props |= dircon::char_prop::kWrite;
      // Wahoo DIRCON only defines READ (0x01), WRITE (0x02), and NOTIFY (0x04) — both BLE Notify
      // and BLE Indicate (e.g. Zwift 0xFC82 00000004 Sync TX) MUST advertise 0x04 on the wire!
      if (chr->canNotify() || chr->canIndicate()) dircon_props |= dircon::char_prop::kNotify;

      std::array<uint8_t, dircon::CharacteristicEntry::kMaxValueBytes> init_buf{};
      std::size_t init_len = 0;
      if (chr->canRead() && ShouldPreReadService(svc_uuid)) {
        const NimBLEAttValue val = chr->readValue();
        if (val.size() > 0 && val.size() <= init_buf.size()) {
          std::memcpy(init_buf.data(), val.data(), val.size());
          init_len = val.size();
        }
      }

      if (!profile.AddCharacteristic(svc_uuid, chr_uuid, dircon_props,
                                     {init_len > 0 ? init_buf.data() : nullptr, init_len})) {
        continue;
      }

      if (is_trainer) {
        if (trainer_binding_count_ < trainer_bindings_.size()) {
          trainer_bindings_[trainer_binding_count_++] = {chr_uuid, chr};
        }
        if (chr_uuid == core::kUuidTacxFecWrite) {
          trainer_fec_write_char_ = chr;
        }
      } else {
        if (hr_binding_count_ < hr_bindings_.size()) {
          hr_bindings_[hr_binding_count_++] = {chr_uuid, chr};
        }
      }

      // Subscribe dashboard telemetry immediately so the round display updates even before Zwift.
      if (core::IsDashboardTelemetryChar(chr_uuid)) {
        SubscribeRemoteChar(chr, true);
      }
    }
  }

  return is_trainer ? has_cycling_service : has_hrs_service;
}

void BleCentral::SyncStaticRead(NimBLERemoteService* svc, uint16_t uuid16) {
  if (svc == nullptr) {
    return;
  }
  NimBLERemoteCharacteristic* chr = svc->getCharacteristic(NimBLEUUID(uuid16));
  if (chr == nullptr || !chr->canRead()) {
    return;
  }
  const NimBLEAttValue val = chr->readValue();
  if (val.size() > 0 && val.size() <= dircon::CharacteristicEntry::kMaxValueBytes) {
    gatt_table_.SetCharacteristicValue(dircon::Uuid128::FromUuid16(uuid16),
                                       {val.data(), val.size()});
    AppendDiag("Synced 0x%04X (%uB)", uuid16, static_cast<unsigned>(val.size()));
  }
}

bool BleCentral::SubscribeChar(NimBLERemoteService* svc, uint16_t uuid16, bool prefer_indicate) {
  if (svc == nullptr) {
    return false;
  }
  NimBLERemoteCharacteristic* chr = svc->getCharacteristic(NimBLEUUID(uuid16));
  if (chr == nullptr) {
    return false;
  }

  auto cb = [this](NimBLERemoteCharacteristic* remote_chr, uint8_t* data, std::size_t len,
                   bool is_notify) {
    (void)is_notify;
    this->EnqueueNotification(remote_chr, data, len);
  };

  bool ok = false;
  if (prefer_indicate && chr->canIndicate()) {
    ok = chr->subscribe(false, cb, true);
  } else if (chr->canNotify()) {
    ok = chr->subscribe(true, cb, true);
  } else if (chr->canIndicate()) {
    ok = chr->subscribe(false, cb, true);
  }

  AppendDiag("Sub 0x%04X (%s): %s", uuid16,
             (prefer_indicate && chr->canIndicate()) ? "ind" : "ntf", ok ? "OK" : "FAIL");
  return ok;
}

bool BleCentral::ConnectTrainer(const NimBLEAddress& addr, const char* name) {
  AppendDiag("Connect trainer '%s' (%s)", name, addr.toString().c_str());

  if (trainer_client_ == nullptr) {
    trainer_client_ = NimBLEDevice::createClient();
    static ClientCallbacks trainer_cbs(*this);
    trainer_client_->setClientCallbacks(&trainer_cbs, false);
    trainer_client_->setConnectTimeout(kConnectTimeoutSec);
  }

  if (!trainer_client_->connect(addr)) {
    AppendDiag("Trainer connect failed (err=%d)", trainer_client_->getLastError());
    AddCooldown(addr, kFailedConnectCooldownMs);
    return false;
  }

  // RAW 1:1 Pass-Through Mode: dynamically mirror all real trainer GATT services (including FC82).
  if (bridge_mode_ == core::BridgeMode::kRawPassthrough) {
    if (MirrorPeripheralProfile(trainer_client_, true)) {
      trainer_cp_char_ = nullptr;
      trainer_protocol_ = TrainerProtocol::kRaw;
      trainer_connected_ = true;
      std::snprintf(trainer_name_, sizeof(trainer_name_), "%s", name);
      FormatMac(addr, trainer_mac_);
      portENTER_CRITICAL(&mux_);
      CacheAddressLocked(trainer_mac_, addr);
      discovered_trainers_.Upsert(trainer_mac_, trainer_name_, -40);
      portEXIT_CRITICAL(&mux_);
      RebuildGattTable();
      AppendDiag("Trainer OK [%s] svcs=%u chrs=%u (heap=%u)", TrainerProtocolName(),
                 static_cast<unsigned>(trainer_profile_.ServiceCount()),
                 static_cast<unsigned>(trainer_binding_count_), ESP.getFreeHeap());
      return true;
    }

    AppendDiag("No cycling svcs on '%s'; disconnecting", name);
    trainer_profile_.Clear();
    trainer_binding_count_ = 0;
    trainer_client_->disconnect();
    AddCooldown(addr, kFailedConnectCooldownMs);
    return false;
  }

  // FTMS Translated Mode (M3.1 fallback): native 0x1826 or Tacx FE-C 6E40FEC1 -> 0x1826.
  NimBLERemoteService* ftms = trainer_client_->getService(NimBLEUUID(kUuidFtms16));
  if (ftms != nullptr) {
    SyncStaticRead(ftms, 0x2ACC);
    SyncStaticRead(ftms, 0x2AD6);
    SyncStaticRead(ftms, 0x2AD8);
    SyncStaticRead(ftms, 0x2AD3);

    trainer_cp_char_ = ftms->getCharacteristic(NimBLEUUID(static_cast<uint16_t>(0x2AD9)));
    trainer_fec_write_char_ = nullptr;

    SubscribeChar(ftms, 0x2AD2, false);
    SubscribeChar(ftms, 0x2AD9, true);
    SubscribeChar(ftms, 0x2ADA, false);
    SubscribeChar(ftms, 0x2AD3, false);

    trainer_protocol_ = TrainerProtocol::kFtms;
    trainer_connected_ = true;
    std::snprintf(trainer_name_, sizeof(trainer_name_), "%s", name);
    FormatMac(addr, trainer_mac_);
    portENTER_CRITICAL(&mux_);
    CacheAddressLocked(trainer_mac_, addr);
    discovered_trainers_.Upsert(trainer_mac_, trainer_name_, -40);
    portEXIT_CRITICAL(&mux_);
    AppendDiag("Trainer OK [FTMS]: '%s' (heap=%u)", trainer_name_, ESP.getFreeHeap());
    return true;
  }

  NimBLERemoteService* tacx_fec = trainer_client_->getService(NimBLEUUID(kUuidTacxFec));
  if (tacx_fec != nullptr) {
    NimBLERemoteCharacteristic* fec_rx =
        tacx_fec->getCharacteristic(NimBLEUUID(kUuidTacxFecNotifyStr));
    NimBLERemoteCharacteristic* fec_tx =
        tacx_fec->getCharacteristic(NimBLEUUID(kUuidTacxFecWriteStr));
    if (fec_rx != nullptr && fec_tx != nullptr) {
      auto cb = [this](NimBLERemoteCharacteristic* remote_chr, uint8_t* data, std::size_t len,
                       bool is_notify) {
        (void)is_notify;
        this->EnqueueNotification(remote_chr, data, len);
      };
      const bool sub_ok = fec_rx->subscribe(true, cb, true);
      AppendDiag("Sub FEC2 (ntf): %s", sub_ok ? "OK" : "FAIL");
      if (sub_ok) {
        tacx_fec_.Reset();
        trainer_cp_char_ = nullptr;
        trainer_fec_write_char_ = fec_tx;
        trainer_protocol_ = TrainerProtocol::kTacxFec;
        trainer_connected_ = true;
        std::snprintf(trainer_name_, sizeof(trainer_name_), "%s", name);
        FormatMac(addr, trainer_mac_);
        portENTER_CRITICAL(&mux_);
        CacheAddressLocked(trainer_mac_, addr);
        discovered_trainers_.Upsert(trainer_mac_, trainer_name_, -40);
        portEXIT_CRITICAL(&mux_);
        AppendDiag("Trainer OK [FE-C]: '%s' (heap=%u)", trainer_name_, ESP.getFreeHeap());
        return true;
      }
    }
  }

  AppendDiag("No FTMS/FE-C on '%s'; listing svcs:", name);
  auto* services = trainer_client_->getServices(true);
  if (services != nullptr) {
    for (auto* svc : *services) {
      if (svc != nullptr) {
        AppendDiag("  svc %s", svc->getUUID().toString().c_str());
      }
    }
  }
  trainer_client_->disconnect();
  AddCooldown(addr, kFailedConnectCooldownMs);
  return false;
}

bool BleCentral::ConnectHr(const NimBLEAddress& addr, const char* name) {
  AppendDiag("Connect HR '%s' (%s)", name, addr.toString().c_str());

  if (hr_client_ == nullptr) {
    hr_client_ = NimBLEDevice::createClient();
    static ClientCallbacks hr_cbs(*this);
    hr_client_->setClientCallbacks(&hr_cbs, false);
    hr_client_->setConnectTimeout(kConnectTimeoutSec);
  }

  if (!hr_client_->connect(addr)) {
    AppendDiag("HR connect failed (err=%d)", hr_client_->getLastError());
    AddCooldown(addr, kFailedConnectCooldownMs);
    return false;
  }

  if (bridge_mode_ == core::BridgeMode::kRawPassthrough) {
    if (!MirrorPeripheralProfile(hr_client_, false)) {
      AppendDiag("No HRS 0x180D on '%s'", name);
      hr_profile_.Clear();
      hr_binding_count_ = 0;
      hr_client_->disconnect();
      AddCooldown(addr, kFailedConnectCooldownMs);
      return false;
    }

    hr_connected_ = true;
    std::snprintf(hr_name_, sizeof(hr_name_), "%s", name);
    FormatMac(addr, hr_mac_);
    portENTER_CRITICAL(&mux_);
    CacheAddressLocked(hr_mac_, addr);
    discovered_hrs_.Upsert(hr_mac_, hr_name_, -40);
    portEXIT_CRITICAL(&mux_);
    RebuildGattTable();
    AppendDiag("HR OK [RAW]: '%s' (heap=%u)", hr_name_, ESP.getFreeHeap());
    return true;
  }

  NimBLERemoteService* hrs = hr_client_->getService(NimBLEUUID(kUuidHrs16));
  if (hrs == nullptr) {
    AppendDiag("No HRS 0x180D on '%s'", name);
    hr_client_->disconnect();
    AddCooldown(addr, kFailedConnectCooldownMs);
    return false;
  }

  SyncStaticRead(hrs, 0x2A38);
  SubscribeChar(hrs, 0x2A37, false);

  hr_connected_ = true;
  std::snprintf(hr_name_, sizeof(hr_name_), "%s", name);
  FormatMac(addr, hr_mac_);
  portENTER_CRITICAL(&mux_);
  CacheAddressLocked(hr_mac_, addr);
  discovered_hrs_.Upsert(hr_mac_, hr_name_, -40);
  portEXIT_CRITICAL(&mux_);
  AppendDiag("HR OK: '%s' (heap=%u)", hr_name_, ESP.getFreeHeap());
  return true;
}

void BleCentral::StartScanIfNeeded(uint32_t now_ms) {
  NimBLEScan* scan = NimBLEDevice::getScan();
  scanning_ = scan->isScanning();

  if (scanning_) {
    return;
  }

  if (manual_scan_requested_) {
    manual_scan_requested_ = false;
    first_scan_done_ = true;
    last_scan_start_ms_ = now_ms;
    portENTER_CRITICAL(&mux_);
    manual_scan_active_ = true;
    portEXIT_CRITICAL(&mux_);
    scan->clearDuplicateCache();
    scan->clearResults();
    if (scan->start(kScanDurationSec, ScanCompleteThunk, false)) {
      scanning_ = true;
      AppendDiag("Manual scan %lus", static_cast<unsigned long>(kScanDurationSec));
    } else {
      portENTER_CRITICAL(&mux_);
      manual_scan_active_ = false;
      portEXIT_CRITICAL(&mux_);
    }
    return;
  }

  if (trainer_connected_ && hr_connected_) {
    return;
  }

  if (!first_scan_done_ || (now_ms - last_scan_start_ms_ >= kScanPeriodMs)) {
    first_scan_done_ = true;
    last_scan_start_ms_ = now_ms;
    portENTER_CRITICAL(&mux_);
    manual_scan_active_ = false;
    portEXIT_CRITICAL(&mux_);
    scan->clearDuplicateCache();
    scan->clearResults();
    if (scan->start(kScanDurationSec, ScanCompleteThunk, false)) {
      scanning_ = true;
      Serial.printf("[ble] Scanning %lus (trainer=%s, hr=%s)\n",
                    static_cast<unsigned long>(kScanDurationSec),
                    trainer_connected_ ? "OK" : "need", hr_connected_ ? "OK" : "need");
    }
  }
}

void BleCentral::Poll() {
  FlushSeenDevicesToDiag();

  // 1. Handle disconnects flagged from NimBLE host task.
  bool trainer_lost = false;
  bool hr_lost = false;
  portENTER_CRITICAL(&mux_);
  trainer_lost = trainer_disconnected_pending_;
  trainer_disconnected_pending_ = false;
  hr_lost = hr_disconnected_pending_;
  hr_disconnected_pending_ = false;
  portEXIT_CRITICAL(&mux_);

  bool need_rebuild = false;
  if (trainer_lost) {
    AppendDiag("Trainer disconnected ('%s')", trainer_name_);
    trainer_connected_ = false;
    trainer_protocol_ = TrainerProtocol::kNone;
    trainer_has_virtual_shift_ = false;
    trainer_cp_char_ = nullptr;
    trainer_fec_write_char_ = nullptr;
    tacx_fec_.Reset();
    trainer_profile_.Clear();
    trainer_binding_count_ = 0;
    trainer_name_[0] = '\0';
    trainer_mac_[0] = '\0';
    need_rebuild = (bridge_mode_ == core::BridgeMode::kRawPassthrough);
  }
  if (hr_lost) {
    AppendDiag("HR disconnected ('%s')", hr_name_);
    hr_connected_ = false;
    hr_profile_.Clear();
    hr_binding_count_ = 0;
    hr_name_[0] = '\0';
    hr_mac_[0] = '\0';
    need_rebuild = need_rebuild || (bridge_mode_ == core::BridgeMode::kRawPassthrough);
  }
  if (need_rebuild) {
    RebuildGattTable();
  }

  // Wait for active scan burst to finish before connecting.
  if (NimBLEDevice::getScan()->isScanning()) {
    scanning_ = true;
    return;
  }
  scanning_ = false;
  portENTER_CRITICAL(&mux_);
  manual_scan_active_ = false;
  portEXIT_CRITICAL(&mux_);

  // 2. Connect pending trainer candidate.
  bool do_trainer = false;
  NimBLEAddress trainer_addr{};
  char trainer_name_copy[32] = "";
  portENTER_CRITICAL(&mux_);
  if (has_trainer_candidate_ && !trainer_connected_) {
    do_trainer = true;
    trainer_addr = trainer_candidate_addr_;
    std::memcpy(trainer_name_copy, trainer_candidate_name_, sizeof(trainer_name_copy));
    has_trainer_candidate_ = false;
  }
  portEXIT_CRITICAL(&mux_);

  if (do_trainer) {
    ConnectTrainer(trainer_addr, trainer_name_copy);
    PersistDiagLogIfDue(millis(), true);
  }

  // 3. Connect pending HR candidate.
  bool do_hr = false;
  NimBLEAddress hr_addr{};
  char hr_name_copy[32] = "";
  portENTER_CRITICAL(&mux_);
  if (has_hr_candidate_ && !hr_connected_) {
    do_hr = true;
    hr_addr = hr_candidate_addr_;
    std::memcpy(hr_name_copy, hr_candidate_name_, sizeof(hr_name_copy));
    has_hr_candidate_ = false;
  }
  portEXIT_CRITICAL(&mux_);

  if (do_hr) {
    ConnectHr(hr_addr, hr_name_copy);
    PersistDiagLogIfDue(millis(), true);
  }

  // 4. Persist any new diag lines and maintain scan duty cycle.
  const uint32_t now_ms = millis();
  PersistDiagLogIfDue(now_ms, false);
  StartScanIfNeeded(now_ms);
}

bool BleCentral::ReadCharacteristic(const dircon::Uuid128& char_uuid, dircon::ByteSpan out_value,
                                    std::size_t& out_len) {
  out_len = 0;
  if (bridge_mode_ == core::BridgeMode::kRawPassthrough) {
    NimBLERemoteCharacteristic* chr = FindRemoteChar(char_uuid);
    if (chr != nullptr && chr->canRead()) {
      const NimBLEAttValue val = chr->readValue();
      const std::size_t n = val.size();
      if (n <= out_value.size) {
        if (n > 0 && out_value.data != nullptr) {
          std::memcpy(out_value.data, val.data(), n);
        }
        out_len = n;
        if (n <= dircon::CharacteristicEntry::kMaxValueBytes) {
          gatt_table_.SetCharacteristicValue(char_uuid, {val.data(), n});
        }
        return true;
      }
    }
  }

  // Serve cached GattTable value (FTMS Translated mode or fallback).
  const dircon::CharacteristicEntry* entry = gatt_table_.FindCharacteristic(char_uuid);
  if (entry == nullptr || entry->value_length > out_value.size) {
    return false;
  }
  if (entry->value_length > 0 && out_value.data != nullptr) {
    std::memcpy(out_value.data, entry->value.data(), entry->value_length);
  }
  out_len = entry->value_length;
  return true;
}

bool BleCentral::WriteCharacteristic(const dircon::Uuid128& char_uuid,
                                     dircon::ConstByteSpan value, dircon::ByteSpan out_response,
                                     std::size_t& out_response_len) {
  out_response_len = 0;
  if (value.data == nullptr || value.size == 0) {
    return false;
  }

  // RAW 1:1 Pass-Through: write raw bytes directly to the matching remote BLE characteristic.
  if (bridge_mode_ == core::BridgeMode::kRawPassthrough) {
    NimBLERemoteCharacteristic* chr = FindRemoteChar(char_uuid);
    if (chr == nullptr || (!chr->canWrite() && !chr->canWriteNoResponse())) {
      AppendDiag("RAW write dropped (no char)");
      return false;
    }
    const bool need_response = !chr->canWriteNoResponse();
    const bool ok = chr->writeValue(value.data, value.size, need_response);
    if (!ok) {
      AppendDiag("RAW write FAIL len=%u resp=%d", static_cast<unsigned>(value.size),
                 need_response ? 1 : 0);
    } else if (char_uuid != core::kUuidTacxFecWrite) {
      static uint8_t logged_raw_writes = 0;
      if (logged_raw_writes < 6) {
        ++logged_raw_writes;
        AppendDiag("RAW wr %s %uB op=0x%02X", chr->getUUID().toString().c_str(),
                   static_cast<unsigned>(value.size), value.data[0]);
      } else {
        Serial.printf("[ble] RAW write %s len=%u resp=%d -> OK\n",
                      chr->getUUID().toString().c_str(), static_cast<unsigned>(value.size),
                      need_response ? 1 : 0);
      }
    }
    return ok;
  }

  // FTMS Translated mode (M3.1 fallback).
  if (char_uuid == dircon::uuids::kCharFtmsControlPoint) {
    if (!trainer_connected_) {
      AppendDiag("FTMS write dropped (no trainer)");
      return false;
    }

    if (trainer_protocol_ == TrainerProtocol::kFtms) {
      if (trainer_cp_char_ == nullptr) {
        return false;
      }
      const bool ok = trainer_cp_char_->writeValue(value.data, value.size, true);
      AppendDiag("FTMS write op=0x%02X len=%u -> %s", value.data[0],
                 static_cast<unsigned>(value.size), ok ? "OK" : "FAIL");
      return ok;
    }

    if (trainer_protocol_ == TrainerProtocol::kTacxFec) {
      if (trainer_fec_write_char_ == nullptr) {
        return false;
      }
      const core::FtmsToTacxResult res = tacx_fec_.TranslateFtmsControlPoint(value);
      if (res.has_fec_command) {
        const bool ok =
            trainer_fec_write_char_->writeValue(res.fec_frame.data(), res.fec_frame.size(), false);
        AppendDiag("FEC3 write op=0x%02X pg=0x%02X -> %s", value.data[0], res.fec_frame[4],
                   ok ? "OK" : "FAIL");
        if (!ok) {
          return false;
        }
      }
      if (res.has_ftms_response) {
        if (out_response.data != nullptr && out_response.size >= res.ftms_response.size()) {
          std::memcpy(out_response.data, res.ftms_response.data(), res.ftms_response.size());
          out_response_len = res.ftms_response.size();
        }
        portENTER_CRITICAL(&mux_);
        queue_.Push(dircon::uuids::kCharFtmsControlPoint,
                    {res.ftms_response.data(), res.ftms_response.size()});
        portEXIT_CRITICAL(&mux_);
      }
      return true;
    }
  }
  return false;
}

void BleCentral::SetNotificationEnabled(const dircon::Uuid128& char_uuid, bool enable) {
  if (bridge_mode_ != core::BridgeMode::kRawPassthrough) {
    return;
  }
  // Keep dashboard telemetry subscribed locally even when Zwift disables notifications.
  if (!enable && core::IsDashboardTelemetryChar(char_uuid)) {
    return;
  }
  NimBLERemoteCharacteristic* chr = FindRemoteChar(char_uuid);
  if (chr == nullptr) {
    return;
  }
  const bool ok = SubscribeRemoteChar(chr, enable);
  AppendDiag("RAW %s %s (%s): %s", enable ? "sub" : "unsub", chr->getUUID().toString().c_str(),
             chr->canNotify() ? "ntf" : "ind", ok ? "OK" : "FAIL");
}

void BleCentral::ResetTrainerResistance() {
  if (trainer_connected_ && trainer_fec_write_char_ != nullptr) {
    std::array<uint8_t, core::kTacxFecFrameBytes> flat{};
    if (core::TacxFecBridge::BuildFlatGradeReset({flat.data(), flat.size()}) == flat.size()) {
      const bool ok = trainer_fec_write_char_->writeValue(flat.data(), flat.size(), false);
      AppendDiag("FEC3 flat reset -> %s", ok ? "OK" : "FAIL");
    }
  }
}

}  // namespace bikebridge::ble
