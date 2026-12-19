#include <unity.h>

#include <array>
#include <cstdint>
#include <cstring>

#include "bridge_core/mock_trainer.h"
#include "dircon/gatt_table.h"
#include "dircon/protocol.h"
#include "dircon/session.h"

namespace {

using namespace bikebridge::core;
using namespace bikebridge::dircon;

void test_encode_indoor_bike_data_and_hr_golden_bytes() {
  // Speed = 32.50 km/h (3250 = 0x0CB2), Cadence = 85.0 rpm (170 = 0x00AA), Power = 250 W (0x00FA)
  std::array<uint8_t, kIndoorBikeDataBytes> ibd{};
  TEST_ASSERT_EQUAL_UINT32(8, EncodeIndoorBikeData(3250, 170, 250, {ibd.data(), ibd.size()}));
  const uint8_t expected_ibd[8] = {0x44, 0x00, 0xB2, 0x0C, 0xAA, 0x00, 0xFA, 0x00};
  TEST_ASSERT_EQUAL_UINT8_ARRAY(expected_ibd, ibd.data(), 8);
  TEST_ASSERT_EQUAL_UINT32(0, EncodeIndoorBikeData(3250, 170, 250, {ibd.data(), 7}));

  // HR = 148 BPM (0x94)
  std::array<uint8_t, kHeartRateMeasurementBytes> hr{};
  TEST_ASSERT_EQUAL_UINT32(2, EncodeHeartRateMeasurement(148, {hr.data(), hr.size()}));
  const uint8_t expected_hr[2] = {0x00, 0x94};
  TEST_ASSERT_EQUAL_UINT8_ARRAY(expected_hr, hr.data(), 2);
  TEST_ASSERT_EQUAL_UINT32(0, EncodeHeartRateMeasurement(148, {hr.data(), 1}));
}

void test_mock_trainer_erg_and_sim_control_over_dircon_session() {
  GattTable table;
  MockTrainer trainer;
  TEST_ASSERT_TRUE(trainer.PopulateGattTable(table));
  TEST_ASSERT_EQUAL_UINT32(3, table.ServiceCount());         // FTMS, HRS, DIS
  TEST_ASSERT_EQUAL_UINT32(12, table.CharacteristicCount()); // 6 + 2 + 4

  Session session(table, trainer.Callbacks());
  std::array<uint8_t, kMaxFrameBytes> resp{};
  std::array<uint8_t, 8> ind_buf{};
  Uuid128 ind_uuid{};

  // Enable indications on FTMS Control Point (0x2AD9)
  {
    std::array<uint8_t, 17> payload{};
    std::memcpy(payload.data(), uuids::kCharFtmsControlPoint.bytes.data(), 16);
    payload[16] = 1;
    DecodedFrame req{};
    req.header = {kProtocolVersion,
                  static_cast<uint8_t>(MessageId::kEnableCharacteristicNotifications), 1, 0, 17};
    req.payload = {payload.data(), payload.size()};
    TEST_ASSERT_EQUAL_UINT32(22, session.HandleFrame(req, {resp.data(), resp.size()}));
  }

  // Request Control (0x00)
  {
    std::array<uint8_t, 17> payload{};
    std::memcpy(payload.data(), uuids::kCharFtmsControlPoint.bytes.data(), 16);
    payload[16] = 0x00;
    DecodedFrame req{};
    req.header = {kProtocolVersion, static_cast<uint8_t>(MessageId::kWriteCharacteristic), 2, 0,
                  17};
    req.payload = {payload.data(), payload.size()};
    TEST_ASSERT_EQUAL_UINT32(22, session.HandleFrame(req, {resp.data(), resp.size()}));
    TEST_ASSERT_TRUE(trainer.Telemetry().control_granted);

    TEST_ASSERT_EQUAL_UINT32(3, trainer.TakePendingIndication(ind_uuid, {ind_buf.data(), ind_buf.size()}));
    TEST_ASSERT_TRUE(ind_uuid == uuids::kCharFtmsControlPoint);
    const uint8_t expected[3] = {0x80, 0x00, 0x01};
    TEST_ASSERT_EQUAL_UINT8_ARRAY(expected, ind_buf.data(), 3);
  }

  // Set Target Power (0x05) = 240 W (0x00F0 LE)
  {
    std::array<uint8_t, 19> payload{};
    std::memcpy(payload.data(), uuids::kCharFtmsControlPoint.bytes.data(), 16);
    payload[16] = 0x05;
    payload[17] = 0xF0;
    payload[18] = 0x00;
    DecodedFrame req{};
    req.header = {kProtocolVersion, static_cast<uint8_t>(MessageId::kWriteCharacteristic), 3, 0,
                  19};
    req.payload = {payload.data(), payload.size()};
    TEST_ASSERT_EQUAL_UINT32(22, session.HandleFrame(req, {resp.data(), resp.size()}));
    TEST_ASSERT_TRUE(trainer.Telemetry().erg_active);
    TEST_ASSERT_EQUAL_INT16(240, trainer.Telemetry().erg_target_watts);

    TEST_ASSERT_EQUAL_UINT32(3, trainer.TakePendingIndication(ind_uuid, {ind_buf.data(), ind_buf.size()}));
    const uint8_t expected[3] = {0x80, 0x05, 0x01};
    TEST_ASSERT_EQUAL_UINT8_ARRAY(expected, ind_buf.data(), 3);

    // Step1Hz keeps power close to ERG target 240 W
    trainer.Step1Hz();
    TEST_ASSERT_INT16_WITHIN(3, 240, trainer.Telemetry().power_watts);
  }

  // Set Indoor Bike Simulation Parameters (0x11): grade = +5.00% (500 = 0x01F4 LE)
  {
    std::array<uint8_t, 23> payload{};
    std::memcpy(payload.data(), uuids::kCharFtmsControlPoint.bytes.data(), 16);
    payload[16] = 0x11;
    payload[17] = 0x00;  // wind low
    payload[18] = 0x00;  // wind high
    payload[19] = 0xF4;  // grade low (500)
    payload[20] = 0x01;  // grade high
    payload[21] = 0x28;  // crr
    payload[22] = 0x33;  // cw
    DecodedFrame req{};
    req.header = {kProtocolVersion, static_cast<uint8_t>(MessageId::kWriteCharacteristic), 4, 0,
                  23};
    req.payload = {payload.data(), payload.size()};
    TEST_ASSERT_EQUAL_UINT32(22, session.HandleFrame(req, {resp.data(), resp.size()}));
    TEST_ASSERT_FALSE(trainer.Telemetry().erg_active);
    TEST_ASSERT_EQUAL_INT16(500, trainer.Telemetry().sim_grade_x100);

    TEST_ASSERT_EQUAL_UINT32(3, trainer.TakePendingIndication(ind_uuid, {ind_buf.data(), ind_buf.size()}));
    const uint8_t expected[3] = {0x80, 0x11, 0x01};
    TEST_ASSERT_EQUAL_UINT8_ARRAY(expected, ind_buf.data(), 3);

    // Step1Hz elevates SIM power on +5% climb (~235 W)
    trainer.Step1Hz();
    TEST_ASSERT_INT16_WITHIN(10, 235, trainer.Telemetry().power_watts);
  }

  // Unsupported opcode (0x99) -> result 0x02 (Not Supported)
  {
    std::array<uint8_t, 17> payload{};
    std::memcpy(payload.data(), uuids::kCharFtmsControlPoint.bytes.data(), 16);
    payload[16] = 0x99;
    DecodedFrame req{};
    req.header = {kProtocolVersion, static_cast<uint8_t>(MessageId::kWriteCharacteristic), 5, 0,
                  17};
    req.payload = {payload.data(), payload.size()};
    TEST_ASSERT_EQUAL_UINT32(22, session.HandleFrame(req, {resp.data(), resp.size()}));

    TEST_ASSERT_EQUAL_UINT32(3, trainer.TakePendingIndication(ind_uuid, {ind_buf.data(), ind_buf.size()}));
    const uint8_t expected[3] = {0x80, 0x99, 0x02};
    TEST_ASSERT_EQUAL_UINT8_ARRAY(expected, ind_buf.data(), 3);
  }
}

}  // namespace

void RunMockTrainerTests() {
  RUN_TEST(test_encode_indoor_bike_data_and_hr_golden_bytes);
  RUN_TEST(test_mock_trainer_erg_and_sim_control_over_dircon_session);
}
