#include "ble_central.h"

#include <Arduino.h>
#include <Preferences.h>

#include <cstdarg>
#include <cstdio>
#include <cstring>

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

  AppendDiag("NimBLE ready (FTMS/Tacx/CPS + HRS)");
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
  char buf[sizeof(prev_boot_log_)];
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
  const uint32_t now_ms = millis();

  bool stop_scan_now = false;
  portENTER_CRITICAL(&mux_);

  // Record in seen_devices_ ring for deferred logging on loop().
  for (auto& s : seen_devices_) {
    if (!s.valid || s.addr == addr) {
      s.valid = true;
      s.addr = addr;
      CopyTruncated(s.name, sizeof(s.name), dev_name.c_str(), "<unnamed>");
      s.rssi = device->getRSSI();
      s.flags |= flags;
      break;
    }
  }

  const bool cooled_down = IsInCooldownLocked(addr, now_ms);
  if (!cooled_down) {
    if (is_trainer && !trainer_connected_ && !has_trainer_candidate_) {
      trainer_candidate_addr_ = addr;
      CopyTruncated(trainer_candidate_name_, sizeof(trainer_candidate_name_), dev_name.c_str(),
                    "FTMS Trainer");
      has_trainer_candidate_ = true;
    }

    if (is_hrs && !hr_connected_ && !has_hr_candidate_) {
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

  // Only stop scan early once BOTH slots are satisfied (connected or have a candidate).
  const bool trainer_ready = trainer_connected_ || has_trainer_candidate_;
  const bool hr_ready = hr_connected_ || has_hr_candidate_;
  stop_scan_now = trainer_ready && hr_ready;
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
      AppendDiag("Saw '%s' (%s) rssi=%d f=0x%X", s.name, s.addr.toString().c_str(), s.rssi,
                 static_cast<unsigned>(s.flags));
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

    if (raw.char_uuid == core::kUuidTacxFecNotify) {
      std::array<uint8_t, core::kIndoorBikeDataBytes> ibd{};
      const std::size_t n =
          tacx_fec_.HandleFecNotification(raw.DataSpan(), {ibd.data(), ibd.size()});
      if (n == core::kIndoorBikeDataBytes) {
        out.char_uuid = dircon::uuids::kCharIndoorBikeData;
        out.length = static_cast<uint8_t>(n);
        std::memcpy(out.data.data(), ibd.data(), n);
        return true;
      }
      // Page 0x10 (speed update) or non-telemetry FE-C page: continue draining queue.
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

  NimBLERemoteService* ftms = trainer_client_->getService(NimBLEUUID(kUuidFtms16));
  if (ftms != nullptr) {
    SyncStaticRead(ftms, 0x2ACC);  // Fitness Machine Feature
    SyncStaticRead(ftms, 0x2AD6);  // Supported Resistance Level Range
    SyncStaticRead(ftms, 0x2AD8);  // Supported Power Range
    SyncStaticRead(ftms, 0x2AD3);  // Training Status (optional)

    trainer_cp_char_ = ftms->getCharacteristic(NimBLEUUID(static_cast<uint16_t>(0x2AD9)));
    trainer_fec_write_char_ = nullptr;

    SubscribeChar(ftms, 0x2AD2, false);  // Indoor Bike Data (notify)
    SubscribeChar(ftms, 0x2AD9, true);   // FTMS Control Point (indicate)
    SubscribeChar(ftms, 0x2ADA, false);  // FTMS Status (notify)
    SubscribeChar(ftms, 0x2AD3, false);  // Training Status (optional notify)

    trainer_protocol_ = TrainerProtocol::kFtms;
    trainer_connected_ = true;
    std::snprintf(trainer_name_, sizeof(trainer_name_), "%s", name);
    AppendDiag("Trainer OK [FTMS]: '%s' (heap=%u)", trainer_name_, ESP.getFreeHeap());
    return true;
  }

  // Fallback for Tacx Neo 2T / Vortex: Tacx FE-C over BLE (6E40FEC1).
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
  AppendDiag("HR OK: '%s' (heap=%u)", hr_name_, ESP.getFreeHeap());
  return true;
}

void BleCentral::StartScanIfNeeded(uint32_t now_ms) {
  NimBLEScan* scan = NimBLEDevice::getScan();
  scanning_ = scan->isScanning();

  if (trainer_connected_ && hr_connected_) {
    if (scanning_) {
      scan->stop();
      scanning_ = false;
    }
    return;
  }

  if (scanning_) {
    return;
  }

  if (!first_scan_done_ || (now_ms - last_scan_start_ms_ >= kScanPeriodMs)) {
    first_scan_done_ = true;
    last_scan_start_ms_ = now_ms;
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

  if (trainer_lost) {
    AppendDiag("Trainer disconnected ('%s')", trainer_name_);
    trainer_connected_ = false;
    trainer_protocol_ = TrainerProtocol::kNone;
    trainer_cp_char_ = nullptr;
    trainer_fec_write_char_ = nullptr;
    tacx_fec_.Reset();
    trainer_name_[0] = '\0';
  }
  if (hr_lost) {
    AppendDiag("HR disconnected ('%s')", hr_name_);
    hr_connected_ = false;
    hr_name_[0] = '\0';
  }

  // Wait for active scan burst to finish before connecting (so both Trainer & HR are discovered).
  if (NimBLEDevice::getScan()->isScanning()) {
    scanning_ = true;
    return;
  }
  scanning_ = false;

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

  // 4. Persist any new scan/disconnect diag lines (throttled) and maintain scan duty cycle.
  const uint32_t now_ms = millis();
  PersistDiagLogIfDue(now_ms, false);
  StartScanIfNeeded(now_ms);
}

bool BleCentral::WriteCharacteristic(const dircon::Uuid128& char_uuid,
                                     dircon::ConstByteSpan value, dircon::ByteSpan out_response,
                                     std::size_t& out_response_len) {
  out_response_len = 0;
  if (value.data == nullptr || value.size == 0) {
    return false;
  }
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

void BleCentral::ResetTrainerResistance() {
  if (trainer_connected_ && trainer_protocol_ == TrainerProtocol::kTacxFec &&
      trainer_fec_write_char_ != nullptr) {
    std::array<uint8_t, core::kTacxFecFrameBytes> flat{};
    if (core::TacxFecBridge::BuildFlatGradeReset({flat.data(), flat.size()}) == flat.size()) {
      const bool ok = trainer_fec_write_char_->writeValue(flat.data(), flat.size(), false);
      AppendDiag("FEC3 flat reset -> %s", ok ? "OK" : "FAIL");
    }
  }
}

}  // namespace bikebridge::ble
