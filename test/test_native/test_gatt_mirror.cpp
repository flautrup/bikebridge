#include <unity.h>

#include <array>
#include <cstdint>
#include <cstring>

#include "bridge_core/ble_telemetry.h"
#include "bridge_core/bridge_controller.h"
#include "bridge_core/gatt_mirror.h"
#include "bridge_core/notification_queue.h"
#include "bridge_core/tacx_fec.h"
#include "dircon/gatt_table.h"

namespace {

using namespace bikebridge;
using namespace bikebridge::core;
using namespace bikebridge::dircon;

const Uuid128 kZwiftAsyncChar = Uuid128::FromBytes({
    0x00, 0x00, 0x00, 0x02, 0x19, 0xCA, 0x46, 0x51,
    0x86, 0xE5, 0xFA, 0x29, 0xDC, 0xDD, 0x09, 0xD1,
});
const Uuid128 kZwiftSyncRxChar = Uuid128::FromBytes({
    0x00, 0x00, 0x00, 0x03, 0x19, 0xCA, 0x46, 0x51,
    0x86, 0xE5, 0xFA, 0x29, 0xDC, 0xDD, 0x09, 0xD1,
});
const Uuid128 kZwiftSyncTxChar = Uuid128::FromBytes({
    0x00, 0x00, 0x00, 0x04, 0x19, 0xCA, 0x46, 0x51,
    0x86, 0xE5, 0xFA, 0x29, 0xDC, 0xDD, 0x09, 0xD1,
});

void test_gatt_mirror_tacx_neo_2t_and_wahoo_hr_merge() {
  MirroredProfile trainer;
  // Internal BLE services that must be filtered out.
  TEST_ASSERT_TRUE(trainer.AddService(kUuidServiceGap));
  TEST_ASSERT_TRUE(trainer.AddService(kUuidServiceGatt));

  // Real Tacx Neo 2T services: CSCS, CPS, Tacx FE-C, Zwift FC82, DIS.
  TEST_ASSERT_TRUE(trainer.AddService(uuids::kServiceCscs));
  TEST_ASSERT_TRUE(trainer.AddCharacteristic(uuids::kServiceCscs, uuids::kCharCscMeasurement,
                                             char_prop::kNotify));
  TEST_ASSERT_TRUE(trainer.AddService(uuids::kServiceCps));
  TEST_ASSERT_TRUE(trainer.AddCharacteristic(uuids::kServiceCps,
                                             uuids::kCharCyclingPowerMeasurement,
                                             char_prop::kNotify));
  TEST_ASSERT_TRUE(trainer.AddService(kUuidTacxFecService));
  TEST_ASSERT_TRUE(
      trainer.AddCharacteristic(kUuidTacxFecService, kUuidTacxFecNotify, char_prop::kNotify));
  TEST_ASSERT_TRUE(
      trainer.AddCharacteristic(kUuidTacxFecService, kUuidTacxFecWrite, char_prop::kWrite));

  TEST_ASSERT_TRUE(trainer.AddService(kUuidServiceZwiftVirtualShift));
  TEST_ASSERT_TRUE(trainer.AddCharacteristic(kUuidServiceZwiftVirtualShift, kZwiftAsyncChar,
                                             char_prop::kNotify));
  TEST_ASSERT_TRUE(trainer.AddCharacteristic(kUuidServiceZwiftVirtualShift, kZwiftSyncRxChar,
                                             char_prop::kWrite));
  TEST_ASSERT_TRUE(trainer.AddCharacteristic(kUuidServiceZwiftVirtualShift, kZwiftSyncTxChar,
                                             char_prop::kIndicate));

  const char* tacx_mfg = "Tacx";
  TEST_ASSERT_TRUE(trainer.AddService(uuids::kServiceDis));
  TEST_ASSERT_TRUE(trainer.AddCharacteristic(
      uuids::kServiceDis, uuids::kCharManufacturerName, char_prop::kRead,
      {reinterpret_cast<const uint8_t*>(tacx_mfg), std::strlen(tacx_mfg)}));

  // Wahoo HR strap profile: GAP, HRS, and duplicate DIS (trainer DIS must win).
  MirroredProfile hr;
  TEST_ASSERT_TRUE(hr.AddService(kUuidServiceGap));
  TEST_ASSERT_TRUE(hr.AddService(uuids::kServiceHrs));
  TEST_ASSERT_TRUE(hr.AddCharacteristic(uuids::kServiceHrs, uuids::kCharHeartRateMeasurement,
                                        char_prop::kNotify));
  const char* wahoo_mfg = "Wahoo";
  TEST_ASSERT_TRUE(hr.AddService(uuids::kServiceDis));
  TEST_ASSERT_TRUE(hr.AddCharacteristic(
      uuids::kServiceDis, uuids::kCharManufacturerName, char_prop::kRead,
      {reinterpret_cast<const uint8_t*>(wahoo_mfg), std::strlen(wahoo_mfg)}));

  GattTable merged;
  char mdns_buf[192] = "";
  TEST_ASSERT_TRUE(BuildMirroredGattTable(trainer, hr, merged, mdns_buf, sizeof(mdns_buf)));

  // 1800 & 1801 filtered; 180A deduplicated -> 6 services total.
  TEST_ASSERT_EQUAL_UINT32(6, merged.ServiceCount());
  TEST_ASSERT_NULL(merged.FindService(kUuidServiceGap));
  TEST_ASSERT_NULL(merged.FindService(kUuidServiceGatt));
  TEST_ASSERT_NOT_NULL(merged.FindService(kUuidServiceZwiftVirtualShift));
  TEST_ASSERT_NOT_NULL(merged.FindService(kUuidTacxFecService));
  TEST_ASSERT_NOT_NULL(merged.FindService(uuids::kServiceHrs));

  // Trainer's DIS value won over HR's duplicate DIS.
  const CharacteristicEntry* mfg = merged.FindCharacteristic(uuids::kCharManufacturerName);
  TEST_ASSERT_NOT_NULL(mfg);
  TEST_ASSERT_EQUAL_UINT32(4, mfg->value_length);
  TEST_ASSERT_EQUAL_MEMORY("Tacx", mfg->value.data(), 4);

  // Zwift FC82 characteristics preserved with exact properties.
  const CharacteristicEntry* sync_tx = merged.FindCharacteristic(kZwiftSyncTxChar);
  TEST_ASSERT_NOT_NULL(sync_tx);
  TEST_ASSERT_EQUAL_HEX8(char_prop::kIndicate, sync_tx->properties);

  // mDNS TXT excludes 180A DIS and includes 1816, 1818, 6E40FEC1, fc82, 180d.
  TEST_ASSERT_EQUAL_STRING("1816,1818,6E40FEC1-B5A3-F393-E0A9-E50E24DCCA9E,fc82,180d", mdns_buf);
}

void test_notification_queue_128b_and_dashboard_char_filter() {
  NotificationQueue q;
  std::array<uint8_t, 120> big_fc82{};
  big_fc82[0] = 0x2A;
  big_fc82[119] = 0xEF;
  TEST_ASSERT_TRUE(q.Push(kZwiftAsyncChar, {big_fc82.data(), big_fc82.size()}));

  QueuedNotification out{};
  TEST_ASSERT_TRUE(q.Pop(out));
  TEST_ASSERT_EQUAL_UINT8(120, out.length);
  TEST_ASSERT_EQUAL_HEX8(0x2A, out.data[0]);
  TEST_ASSERT_EQUAL_HEX8(0xEF, out.data[119]);

  // Oversized payload (> 128 B) safely rejected.
  std::array<uint8_t, 129> too_big{};
  TEST_ASSERT_FALSE(q.Push(kZwiftAsyncChar, {too_big.data(), too_big.size()}));

  // Dashboard telemetry identification.
  TEST_ASSERT_TRUE(IsDashboardTelemetryChar(uuids::kCharIndoorBikeData));
  TEST_ASSERT_TRUE(IsDashboardTelemetryChar(kUuidTacxFecNotify));
  TEST_ASSERT_TRUE(IsDashboardTelemetryChar(uuids::kCharCyclingPowerMeasurement));
  TEST_ASSERT_TRUE(IsDashboardTelemetryChar(uuids::kCharHeartRateMeasurement));
  TEST_ASSERT_FALSE(IsDashboardTelemetryChar(kZwiftAsyncChar));
  TEST_ASSERT_FALSE(IsDashboardTelemetryChar(kZwiftSyncTxChar));
  TEST_ASSERT_EQUAL_STRING("RAW 1:1", BridgeModeName(BridgeMode::kRawPassthrough));
  TEST_ASSERT_EQUAL_STRING("FTMS", BridgeModeName(BridgeMode::kFtmsTranslated));
}

void test_bridge_controller_passive_raw_telemetry_snooping() {
  BridgeController ctrl;
  ctrl.SetTrainerConnected(true);

  auto set_fec_checksum = [](uint8_t frame[13]) {
    uint8_t x = 0;
    for (int i = 0; i < 12; ++i) {
      x ^= frame[i];
    }
    frame[12] = x;
  };

  // Raw Tacx FE-C Page 0x10 (speed = 10000 mm/s = 36.00 km/h) on 6E40FEC2.
  uint8_t pg10[13] = {0xA4, 0x09, 0x4E, 0x05, 0x10, 0x19, 0x00, 0x00, 0x10, 0x27, 0xFF, 0x30, 0x00};
  set_fec_checksum(pg10);
  ctrl.OnNotification(kUuidTacxFecNotify, {pg10, sizeof(pg10)}, 1000);

  // Raw Tacx FE-C Page 0x19 (cadence = 88 rpm, power = 245 W = 0x00F5) on 6E40FEC2.
  uint8_t pg19[13] = {0xA4, 0x09, 0x4E, 0x05, 0x19, 0x01, 88, 0x00, 0x00, 0xF5, 0x00, 0x30, 0x00};
  set_fec_checksum(pg19);
  ctrl.OnNotification(kUuidTacxFecNotify, {pg19, sizeof(pg19)}, 1250);

  TEST_ASSERT_TRUE(ctrl.Telemetry().has_power);
  TEST_ASSERT_EQUAL_INT16(245, ctrl.Telemetry().power_watts);
  TEST_ASSERT_TRUE(ctrl.Telemetry().has_cadence);
  TEST_ASSERT_EQUAL_UINT16(176, ctrl.Telemetry().cadence_rpm_x2);
  TEST_ASSERT_TRUE(ctrl.Telemetry().has_speed);
  TEST_ASSERT_EQUAL_UINT16(3600, ctrl.Telemetry().speed_kmh_x100);

  // Raw Cycling Power Measurement (0x2A63): flags=0x0000, watts=312 (0x0138).
  const uint8_t cps[4] = {0x00, 0x00, 0x38, 0x01};
  ctrl.OnNotification(uuids::kCharCyclingPowerMeasurement, {cps, sizeof(cps)}, 1500);
  TEST_ASSERT_EQUAL_INT16(312, ctrl.Telemetry().power_watts);

  // Truncated CPS safely ignored.
  const uint8_t bad_cps[3] = {0x00, 0x00, 0x01};
  int16_t dummy = 0;
  TEST_ASSERT_FALSE(ParseCyclingPowerMeasurement({bad_cps, sizeof(bad_cps)}, dummy));
}

}  // namespace

void RunGattMirrorTests() {
  RUN_TEST(test_gatt_mirror_tacx_neo_2t_and_wahoo_hr_merge);
  RUN_TEST(test_notification_queue_128b_and_dashboard_char_filter);
  RUN_TEST(test_bridge_controller_passive_raw_telemetry_snooping);
}
