#pragma once

#include <NimBLEDevice.h>
#include <freertos/FreeRTOS.h>
#include <freertos/portmacro.h>

#include <array>
#include <cstddef>
#include <cstdint>

#include "bridge_core/gatt_mirror.h"
#include "bridge_core/notification_queue.h"
#include "bridge_core/tacx_fec.h"
#include "bridge_core/ui_model.h"
#include "dircon/gatt_table.h"
#include "dircon/protocol.h"
#include "dircon/uuid.h"

namespace bikebridge::ble {

// Dual-slot NimBLE Central managing one smart trainer (Tacx Neo 2T / FTMS / FE-C / Zwift FC82)
// and one Heart Rate strap (0x180D, e.g. Wahoo TRACKR HR) concurrently with Wi-Fi.
class BleCentral {
 public:
  static constexpr std::size_t kDiagLogLines = 12;
  static constexpr std::size_t kDiagLineCap = 80;
  static constexpr std::size_t kMdnsUuidsCap = 192;

  explicit BleCentral(dircon::GattTable& gatt_table);

  // Initializes NimBLE stack, loads NVS preferences (bridge mode & preferred MACs),
  // populates initial GATT table, and configures coexistence-friendly scan parameters.
  void Begin();

  // Runs non-blocking scan duty-cycling, pending peripheral connections, and disconnect cleanup.
  void Poll();

  // Thread-safely pops the next queued BLE notification/indication for forwarding on loop().
  bool PopNotification(core::QueuedNotification& out);

  enum class TrainerProtocol : uint8_t {
    kNone = 0,
    kFtms,
    kTacxFec,
    kRaw,
  };

  // Dynamic DIRCON GATT proxy callbacks (called from loop() via dircon::Session).
  bool ReadCharacteristic(const dircon::Uuid128& char_uuid, dircon::ByteSpan out_value,
                          std::size_t& out_len);
  bool WriteCharacteristic(const dircon::Uuid128& char_uuid, dircon::ConstByteSpan value,
                           dircon::ByteSpan out_response, std::size_t& out_response_len);
  void SetNotificationEnabled(const dircon::Uuid128& char_uuid, bool enable);

  // Resets trainer resistance to 0.00% grade when a DIRCON client disconnects (Tacx FE-C).
  void ResetTrainerResistance();

  // Bridge mode (RAW 1:1 Pass-Through default vs FTMS Translated fallback), persisted in NVS.
  core::BridgeMode ActiveBridgeMode() const { return bridge_mode_; }
  void SetBridgeMode(core::BridgeMode mode);
  void ToggleBridgeMode();

  // Returns true once whenever GattTable/mDNS service list changed (copies formatted TXT).
  bool ConsumeGattChanged(char* out_mdns_uuids, std::size_t out_mdns_cap);
  const char* CurrentMdnsUuids() const { return current_mdns_uuids_; }

  bool IsTrainerConnected() const { return trainer_connected_; }
  TrainerProtocol ActiveTrainerProtocol() const { return trainer_protocol_; }
  bool TrainerHasVirtualShifting() const { return trainer_has_virtual_shift_; }
  const char* TrainerProtocolName() const;
  bool IsHrConnected() const { return hr_connected_; }
  bool IsScanning() const { return scanning_; }
  const char* TrainerName() const { return trainer_name_; }
  const char* HrName() const { return hr_name_; }
  const char* ConnectedTrainerMac() const { return trainer_mac_; }
  const char* ConnectedHrMac() const { return hr_mac_; }
  const char* PreferredTrainerMac() const { return preferred_trainer_mac_; }
  const char* PreferredHrMac() const { return preferred_hr_mac_; }
  uint32_t DroppedNotifications() const { return queue_.DroppedCount(); }

  // Thread-safe snapshots of discovered nearby sensors for the touchscreen device picker.
  void CopyDiscoveredTrainers(core::BleDeviceList& out);
  void CopyDiscoveredHrs(core::BleDeviceList& out);

  // Picker actions (must be called from loop(), never from LVGL or NimBLE callbacks).
  void SelectTrainer(const char* mac, const char* name);
  void SelectHr(const char* mac, const char* name);
  void ClearPreferredTrainer();
  void ClearPreferredHr();
  void TriggerRescan();

  // Copies recent BLE diagnostic lines (oldest to newest) into out for Serial/Wi-Fi debugging.
  std::size_t FormatDiagLog(char* out, std::size_t out_cap);

  // Returns the BLE diagnostic log persisted to NVS flash during the previous boot.
  const char* PreviousBootDiagLog() const { return prev_boot_log_; }

 private:
  class ScanCallbacks;
  class ClientCallbacks;

  struct SeenDevice {
    bool valid = false;
    NimBLEAddress addr{};
    char name[24] = "";
    int rssi = 0;
    uint8_t flags = 0;  // bit0=ftms, bit1=tacx, bit2=cps, bit3=hrs
  };

  struct CooldownEntry {
    bool active = false;
    NimBLEAddress addr{};
    uint32_t expires_ms = 0;
  };

  struct AddrCacheEntry {
    bool valid = false;
    char mac[core::BleDeviceInfo::kMacCap] = "";
    NimBLEAddress addr{};
  };

  struct RemoteCharBinding {
    dircon::Uuid128 char_uuid{};
    NimBLERemoteCharacteristic* chr = nullptr;
  };

  void OnAdvertisedDevice(NimBLEAdvertisedDevice* device);
  void OnClientDisconnected(NimBLEClient* client);
  void EnqueueNotification(NimBLERemoteCharacteristic* chr, const uint8_t* data, std::size_t len);

  bool ConnectTrainer(const NimBLEAddress& addr, const char* name);
  bool ConnectHr(const NimBLEAddress& addr, const char* name);
  bool MirrorPeripheralProfile(NimBLEClient* client, bool is_trainer);
  void RebuildGattTable();
  NimBLERemoteCharacteristic* FindRemoteChar(const dircon::Uuid128& char_uuid) const;
  bool SubscribeRemoteChar(NimBLERemoteCharacteristic* chr, bool enable);
  void SyncStaticRead(NimBLERemoteService* svc, uint16_t uuid16);
  bool SubscribeChar(NimBLERemoteService* svc, uint16_t uuid16, bool prefer_indicate);
  void StartScanIfNeeded(uint32_t now_ms);

  bool IsInCooldownLocked(const NimBLEAddress& addr, uint32_t now_ms) const;
  void AddCooldown(const NimBLEAddress& addr, uint32_t duration_ms);
  void ClearCooldowns();
  void CacheAddressLocked(const char* mac, const NimBLEAddress& addr);
  bool LookupCachedAddressLocked(const char* mac, NimBLEAddress& out_addr) const;
  void LoadConfigFromNvs();
  void SavePreferredMac(const char* key, const char* mac);
  void SaveBridgeModeToNvs(core::BridgeMode mode);
  void AppendDiag(const char* fmt, ...);
  void FlushSeenDevicesToDiag();
  void LoadPreviousBootLog();
  void PersistDiagLogIfDue(uint32_t now_ms, bool force = false);

  static void FormatMac(const NimBLEAddress& addr, char out[core::BleDeviceInfo::kMacCap]);
  static dircon::Uuid128 ToDirconUuid(const NimBLEUUID& uuid);

  dircon::GattTable& gatt_table_;
  core::NotificationQueue queue_{};
  portMUX_TYPE mux_ = portMUX_INITIALIZER_UNLOCKED;

  core::BridgeMode bridge_mode_ = core::BridgeMode::kRawPassthrough;
  bool gatt_changed_ = false;
  char current_mdns_uuids_[kMdnsUuidsCap] = "";

  NimBLEClient* trainer_client_ = nullptr;
  NimBLERemoteCharacteristic* trainer_cp_char_ = nullptr;
  NimBLERemoteCharacteristic* trainer_fec_write_char_ = nullptr;
  TrainerProtocol trainer_protocol_ = TrainerProtocol::kNone;
  bool trainer_has_virtual_shift_ = false;
  core::TacxFecBridge tacx_fec_{};
  NimBLEClient* hr_client_ = nullptr;

  core::MirroredProfile trainer_profile_{};
  core::MirroredProfile hr_profile_{};
  std::array<RemoteCharBinding, core::MirroredProfile::kMaxCharacteristics> trainer_bindings_{};
  std::size_t trainer_binding_count_ = 0;
  std::array<RemoteCharBinding, 12> hr_bindings_{};
  std::size_t hr_binding_count_ = 0;

  bool trainer_connected_ = false;
  bool hr_connected_ = false;
  bool scanning_ = false;
  bool first_scan_done_ = false;
  bool manual_scan_requested_ = false;
  bool manual_scan_active_ = false;
  uint32_t last_scan_start_ms_ = 0;

  // Cross-task handoff fields protected by mux_.
  bool has_trainer_candidate_ = false;
  NimBLEAddress trainer_candidate_addr_{};
  char trainer_candidate_name_[32] = "";

  bool has_hr_candidate_ = false;
  NimBLEAddress hr_candidate_addr_{};
  char hr_candidate_name_[32] = "";

  bool trainer_disconnected_pending_ = false;
  bool hr_disconnected_pending_ = false;

  std::array<SeenDevice, 6> seen_devices_{};
  std::array<CooldownEntry, 6> cooldowns_{};
  std::array<AddrCacheEntry, 12> addr_cache_{};
  core::BleDeviceList discovered_trainers_{};
  core::BleDeviceList discovered_hrs_{};

  char trainer_name_[32] = "";
  char hr_name_[32] = "";
  char trainer_mac_[core::BleDeviceInfo::kMacCap] = "";
  char hr_mac_[core::BleDeviceInfo::kMacCap] = "";
  char preferred_trainer_mac_[core::BleDeviceInfo::kMacCap] = "";
  char preferred_hr_mac_[core::BleDeviceInfo::kMacCap] = "";

  std::array<std::array<char, kDiagLineCap>, kDiagLogLines> diag_lines_{};
  std::size_t diag_head_ = 0;
  std::size_t diag_count_ = 0;
  bool diag_dirty_ = false;
  uint32_t last_nvs_save_ms_ = 0;
  char prev_boot_log_[768] = "";
};

}  // namespace bikebridge::ble
