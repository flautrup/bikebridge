#pragma once

#include <NimBLEDevice.h>
#include <freertos/FreeRTOS.h>
#include <freertos/portmacro.h>

#include <array>
#include <cstddef>
#include <cstdint>

#include "bridge_core/notification_queue.h"
#include "bridge_core/tacx_fec.h"
#include "dircon/gatt_table.h"
#include "dircon/protocol.h"
#include "dircon/uuid.h"

namespace bikebridge::ble {

// Dual-slot NimBLE Central managing one FTMS smart trainer (0x1826, e.g. Tacx Neo 2T)
// and one Heart Rate strap (0x180D, e.g. Wahoo TICKR/TRACKR) concurrently with Wi-Fi.
class BleCentral {
 public:
  static constexpr std::size_t kDiagLogLines = 12;
  static constexpr std::size_t kDiagLineCap = 80;

  explicit BleCentral(dircon::GattTable& gatt_table);

  // Initializes NimBLE stack and configures conservative coexistence-friendly scan parameters.
  void Begin();

  // Runs non-blocking scan duty-cycling, pending peripheral connections, and disconnect cleanup.
  void Poll();

  // Thread-safely pops the next queued BLE notification/indication for forwarding on loop().
  bool PopNotification(core::QueuedNotification& out);

  enum class TrainerProtocol : uint8_t {
    kNone = 0,
    kFtms,
    kTacxFec,
  };

  // Forwards a DIRCON Write Characteristic payload (e.g. FTMS Control Point 0x2AD9) to BLE.
  // For Tacx FE-C trainers, translates to 6E40FEC3 and populates out_response (0x80 reply).
  bool WriteCharacteristic(const dircon::Uuid128& char_uuid, dircon::ConstByteSpan value,
                           dircon::ByteSpan out_response, std::size_t& out_response_len);

  // Resets trainer resistance to 0.00% grade when a DIRCON client disconnects (Tacx FE-C).
  void ResetTrainerResistance();

  bool IsTrainerConnected() const { return trainer_connected_; }
  TrainerProtocol ActiveTrainerProtocol() const { return trainer_protocol_; }
  const char* TrainerProtocolName() const;
  bool IsHrConnected() const { return hr_connected_; }
  bool IsScanning() const { return scanning_; }
  const char* TrainerName() const { return trainer_name_; }
  const char* HrName() const { return hr_name_; }
  uint32_t DroppedNotifications() const { return queue_.DroppedCount(); }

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

  void OnAdvertisedDevice(NimBLEAdvertisedDevice* device);
  void OnClientDisconnected(NimBLEClient* client);
  void EnqueueNotification(NimBLERemoteCharacteristic* chr, const uint8_t* data, std::size_t len);

  bool ConnectTrainer(const NimBLEAddress& addr, const char* name);
  bool ConnectHr(const NimBLEAddress& addr, const char* name);
  void SyncStaticRead(NimBLERemoteService* svc, uint16_t uuid16);
  bool SubscribeChar(NimBLERemoteService* svc, uint16_t uuid16, bool prefer_indicate);
  void StartScanIfNeeded(uint32_t now_ms);

  bool IsInCooldownLocked(const NimBLEAddress& addr, uint32_t now_ms) const;
  void AddCooldown(const NimBLEAddress& addr, uint32_t duration_ms);
  void AppendDiag(const char* fmt, ...);
  void FlushSeenDevicesToDiag();
  void LoadPreviousBootLog();
  void PersistDiagLogIfDue(uint32_t now_ms, bool force = false);

  static dircon::Uuid128 ToDirconUuid(const NimBLEUUID& uuid);

  dircon::GattTable& gatt_table_;
  core::NotificationQueue queue_{};
  portMUX_TYPE mux_ = portMUX_INITIALIZER_UNLOCKED;

  NimBLEClient* trainer_client_ = nullptr;
  NimBLERemoteCharacteristic* trainer_cp_char_ = nullptr;
  NimBLERemoteCharacteristic* trainer_fec_write_char_ = nullptr;
  TrainerProtocol trainer_protocol_ = TrainerProtocol::kNone;
  core::TacxFecBridge tacx_fec_{};
  NimBLEClient* hr_client_ = nullptr;

  bool trainer_connected_ = false;
  bool hr_connected_ = false;
  bool scanning_ = false;
  bool first_scan_done_ = false;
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

  char trainer_name_[32] = "";
  char hr_name_[32] = "";

  std::array<std::array<char, kDiagLineCap>, kDiagLogLines> diag_lines_{};
  std::size_t diag_head_ = 0;
  std::size_t diag_count_ = 0;
  bool diag_dirty_ = false;
  uint32_t last_nvs_save_ms_ = 0;
  char prev_boot_log_[768] = "";
};

}  // namespace bikebridge::ble
