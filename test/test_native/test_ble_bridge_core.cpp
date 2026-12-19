#include <unity.h>

#include <array>
#include <cstdint>

#include "bridge_core/ble_telemetry.h"
#include "bridge_core/bridge_controller.h"
#include "bridge_core/notification_queue.h"
#include "dircon/gatt_table.h"
#include "dircon/uuid.h"

namespace {

using namespace bikebridge::core;
using namespace bikebridge::dircon;

void test_parse_indoor_bike_data_tacx_neo_multi_flag_packet() {
  // Typical Tacx Neo 2T FTMS 0x2AD2 flags:
  // bit 0 = 0 (Inst Speed 2B)
  // bit 2 = 1 (Inst Cadence 2B)
  // bit 4 = 1 (Total Distance 3B)
  // bit 5 = 1 (Resistance Level 2B)
  // bit 6 = 1 (Inst Power 2B)
  // bit 8 = 1 (Expended Energy 5B trailing)
  // flags = 0x0174 -> LE {0x74, 0x01}
  const uint8_t pkt[] = {
      0x74, 0x01,        // flags
      0xD4, 0x0D,        // speed = 3540 -> 35.40 km/h
      0xB4, 0x00,        // cadence = 180 -> 90.0 rpm
      0x20, 0x4E, 0x00,  // total distance = 20000 m (3 bytes)
      0x0A, 0x00,        // resistance = 10
      0x0E, 0x01,        // power = 270 W
      0x10, 0x00, 0x05, 0x00, 0x01,  // expended energy (ignored trailing)
  };

  ParsedIndoorBikeData parsed{};
  TEST_ASSERT_TRUE(ParseIndoorBikeData({pkt, sizeof(pkt)}, parsed));
  TEST_ASSERT_TRUE(parsed.has_speed);
  TEST_ASSERT_EQUAL_UINT16(3540, parsed.speed_kmh_x100);
  TEST_ASSERT_TRUE(parsed.has_cadence);
  TEST_ASSERT_EQUAL_UINT16(180, parsed.cadence_rpm_x2);
  TEST_ASSERT_TRUE(parsed.has_power);
  TEST_ASSERT_EQUAL_INT16(270, parsed.power_watts);
}

void test_parse_indoor_bike_data_more_data_and_truncation() {
  // bit 0 = 1 (More Data: NO Instantaneous Speed), bit 6 = 1 (Inst Power only)
  const uint8_t power_only[4] = {0x41, 0x00, 0xC8, 0x00};  // 200 W
  ParsedIndoorBikeData parsed{};
  TEST_ASSERT_TRUE(ParseIndoorBikeData({power_only, sizeof(power_only)}, parsed));
  TEST_ASSERT_FALSE(parsed.has_speed);
  TEST_ASSERT_FALSE(parsed.has_cadence);
  TEST_ASSERT_TRUE(parsed.has_power);
  TEST_ASSERT_EQUAL_INT16(200, parsed.power_watts);

  // Truncated packet claiming power present without enough bytes
  const uint8_t truncated[3] = {0x41, 0x00, 0xC8};
  TEST_ASSERT_FALSE(ParseIndoorBikeData({truncated, sizeof(truncated)}, parsed));
  TEST_ASSERT_FALSE(ParseIndoorBikeData({nullptr, 0}, parsed));
}

void test_parse_heart_rate_8bit_and_16bit() {
  uint16_t bpm = 0;

  // 8-bit format (flags bit 0 == 0), e.g. Wahoo TICKR: 156 BPM + RR-interval trailing
  const uint8_t hr8[4] = {0x10, 156, 0x80, 0x02};
  TEST_ASSERT_TRUE(ParseHeartRateMeasurement({hr8, sizeof(hr8)}, bpm));
  TEST_ASSERT_EQUAL_UINT16(156, bpm);

  // 16-bit format (flags bit 0 == 1): 182 BPM (0x00B6 LE)
  const uint8_t hr16[3] = {0x01, 0xB6, 0x00};
  TEST_ASSERT_TRUE(ParseHeartRateMeasurement({hr16, sizeof(hr16)}, bpm));
  TEST_ASSERT_EQUAL_UINT16(182, bpm);

  // Truncated 16-bit HR packet rejected
  const uint8_t hr16_bad[2] = {0x01, 0xB6};
  TEST_ASSERT_FALSE(ParseHeartRateMeasurement({hr16_bad, sizeof(hr16_bad)}, bpm));
  TEST_ASSERT_FALSE(ParseHeartRateMeasurement({nullptr, 0}, bpm));
}

void test_notification_queue_wraparound_and_drop_oldest() {
  NotificationQueue q;
  TEST_ASSERT_TRUE(q.Empty());

  // Push 20 items into a 16-slot queue -> oldest 4 dropped, items 4..19 remain
  for (uint8_t i = 0; i < 20; ++i) {
    const uint8_t payload[1] = {i};
    TEST_ASSERT_TRUE(q.Push(uuids::kCharHeartRateMeasurement, {payload, 1}));
  }
  TEST_ASSERT_EQUAL_UINT32(NotificationQueue::kCapacity, q.Size());
  TEST_ASSERT_EQUAL_UINT32(4, q.DroppedCount());

  QueuedNotification item{};
  for (uint8_t expected = 4; expected < 20; ++expected) {
    TEST_ASSERT_TRUE(q.Pop(item));
    TEST_ASSERT_TRUE(item.char_uuid == uuids::kCharHeartRateMeasurement);
    TEST_ASSERT_EQUAL_UINT8(1, item.length);
    TEST_ASSERT_EQUAL_UINT8(expected, item.data[0]);
  }
  TEST_ASSERT_TRUE(q.Empty());
  TEST_ASSERT_FALSE(q.Pop(item));

  // Oversized payload rejected
  std::array<uint8_t, QueuedNotification::kMaxDataBytes + 1> big{};
  TEST_ASSERT_FALSE(q.Push(uuids::kCharIndoorBikeData, {big.data(), big.size()}));
}

void test_bridge_controller_state_transitions_and_staleness() {
  GattTable table;
  BridgeController ctrl;
  TEST_ASSERT_TRUE(ctrl.PopulateDefaultGattTable(table));
  TEST_ASSERT_EQUAL_UINT32(3, table.ServiceCount());
  TEST_ASSERT_EQUAL_UINT32(13, table.CharacteristicCount());

  TEST_ASSERT_EQUAL_INT(BridgeState::kIdle, ctrl.ComputeState());

  ctrl.SetBleScanning(true);
  TEST_ASSERT_EQUAL_INT(BridgeState::kScanningBle, ctrl.ComputeState());

  ctrl.SetTrainerConnected(true);
  TEST_ASSERT_EQUAL_INT(BridgeState::kBleConnected, ctrl.ComputeState());

  ctrl.SetDirconAdvertising(true);
  TEST_ASSERT_EQUAL_INT(BridgeState::kDirconAdvertising, ctrl.ComputeState());

  ctrl.SetDirconClientConnected(true);
  TEST_ASSERT_EQUAL_INT(BridgeState::kBridging, ctrl.ComputeState());

  // Feed live FTMS + HR notifications
  const uint8_t ibd[8] = {0x44, 0x00, 0x80, 0x0C, 0xB0, 0x00, 0xDC, 0x00};  // 32.00 km/h, 88 rpm, 220 W
  const uint8_t hr[2] = {0x00, 152};
  ctrl.OnNotification(uuids::kCharIndoorBikeData, {ibd, sizeof(ibd)}, 1000);
  ctrl.OnNotification(uuids::kCharHeartRateMeasurement, {hr, sizeof(hr)}, 2000);

  TEST_ASSERT_TRUE(ctrl.Telemetry().has_power);
  TEST_ASSERT_EQUAL_INT16(220, ctrl.Telemetry().power_watts);
  TEST_ASSERT_TRUE(ctrl.Telemetry().has_cadence);
  TEST_ASSERT_EQUAL_UINT16(176, ctrl.Telemetry().cadence_rpm_x2);
  TEST_ASSERT_TRUE(ctrl.Telemetry().has_hr);
  TEST_ASSERT_EQUAL_UINT16(152, ctrl.Telemetry().heart_rate_bpm);

  // At t=6000ms (5000ms after trainer, 4000ms after HR): trainer expires, HR remains fresh
  ctrl.ExpireStale(6000, 5000);
  TEST_ASSERT_FALSE(ctrl.Telemetry().has_power);
  TEST_ASSERT_FALSE(ctrl.Telemetry().has_cadence);
  TEST_ASSERT_TRUE(ctrl.Telemetry().has_hr);

  // Disconnecting HR clears HR immediately
  ctrl.SetHrConnected(false);
  TEST_ASSERT_FALSE(ctrl.Telemetry().has_hr);
}

}  // namespace

void RunBleBridgeCoreTests() {
  RUN_TEST(test_parse_indoor_bike_data_tacx_neo_multi_flag_packet);
  RUN_TEST(test_parse_indoor_bike_data_more_data_and_truncation);
  RUN_TEST(test_parse_heart_rate_8bit_and_16bit);
  RUN_TEST(test_notification_queue_wraparound_and_drop_oldest);
  RUN_TEST(test_bridge_controller_state_transitions_and_staleness);
}
