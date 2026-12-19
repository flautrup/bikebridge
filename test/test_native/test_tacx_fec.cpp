#include <unity.h>

#include <array>
#include <cstdint>

#include "bridge_core/ble_telemetry.h"
#include "bridge_core/tacx_fec.h"

namespace {

using namespace bikebridge::core;
using namespace bikebridge::dircon;

void test_tacx_fec_shiftr_golden_control_frames() {
  // 110 W (440 = 0x01B8): A4 09 4E 05 31 FF FF FF FF FF B8 01 91
  std::array<uint8_t, kTacxFecFrameBytes> out{};
  TEST_ASSERT_EQUAL_UINT32(13, EncodeTacxFecTargetPower(110 * 4, {out.data(), out.size()}));
  const uint8_t exp_110w[13] = {0xA4, 0x09, 0x4E, 0x05, 0x31, 0xFF, 0xFF,
                                0xFF, 0xFF, 0xFF, 0xB8, 0x01, 0x91};
  TEST_ASSERT_EQUAL_UINT8_ARRAY(exp_110w, out.data(), 13);
  TEST_ASSERT_TRUE(ValidateTacxFecFrame({out.data(), out.size()}));

  // 115 W (460 = 0x01CC): A4 09 4E 05 31 FF FF FF FF FF CC 01 E5
  TEST_ASSERT_EQUAL_UINT32(13, EncodeTacxFecTargetPower(115 * 4, {out.data(), out.size()}));
  const uint8_t exp_115w[13] = {0xA4, 0x09, 0x4E, 0x05, 0x31, 0xFF, 0xFF,
                                0xFF, 0xFF, 0xFF, 0xCC, 0x01, 0xE5};
  TEST_ASSERT_EQUAL_UINT8_ARRAY(exp_115w, out.data(), 13);

  // Track resistance 0.00% (0x4E20), crr=0xFF: A4 09 4E 05 33 FF FF FF FF 20 4E FF 44
  TEST_ASSERT_EQUAL_UINT32(13, TacxFecBridge::BuildFlatGradeReset({out.data(), out.size()}));
  const uint8_t exp_flat[13] = {0xA4, 0x09, 0x4E, 0x05, 0x33, 0xFF, 0xFF,
                                0xFF, 0xFF, 0x20, 0x4E, 0xFF, 0x44};
  TEST_ASSERT_EQUAL_UINT8_ARRAY(exp_flat, out.data(), 13);
  TEST_ASSERT_TRUE(ValidateTacxFecFrame({out.data(), out.size()}));
}

void test_tacx_fec_telemetry_pages_to_ftms_ibd() {
  TacxFecBridge bridge;
  std::array<uint8_t, kIndoorBikeDataBytes> ibd{};

  // Page 0x10 (General FE Data): speed = 10.000 m/s = 10000 = 0x2710 -> 36.00 km/h (3600)
  std::array<uint8_t, 13> page10 = {0xA4, 0x09, 0x4E, 0x05, 0x10, 0x19, 0x00,
                                    0x00, 0x10, 0x27, 0xFF, 0x30, 0x00};
  page10[12] = ComputeAntXorChecksum(page10.data(), 12);
  TEST_ASSERT_EQUAL_UINT32(0, bridge.HandleFecNotification({page10.data(), 13},
                                                           {ibd.data(), ibd.size()}));
  TEST_ASSERT_EQUAL_UINT16(3600, bridge.LastSpeedKmhX100());

  // Page 0x19 (Specific Trainer Data): cadence = 92 rpm (0x5C), power = 265 W (0x0109)
  std::array<uint8_t, 13> page19 = {0xA4, 0x09, 0x4E, 0x05, 0x19, 0x01, 0x5C,
                                    0x00, 0x00, 0x09, 0x01, 0x30, 0x00};
  page19[12] = ComputeAntXorChecksum(page19.data(), 12);
  TEST_ASSERT_EQUAL_UINT32(8, bridge.HandleFecNotification({page19.data(), 13},
                                                           {ibd.data(), ibd.size()}));

  ParsedIndoorBikeData parsed{};
  TEST_ASSERT_TRUE(ParseIndoorBikeData({ibd.data(), ibd.size()}, parsed));
  TEST_ASSERT_TRUE(parsed.has_speed);
  TEST_ASSERT_EQUAL_UINT16(3600, parsed.speed_kmh_x100);
  TEST_ASSERT_TRUE(parsed.has_cadence);
  TEST_ASSERT_EQUAL_UINT16(184, parsed.cadence_rpm_x2);
  TEST_ASSERT_TRUE(parsed.has_power);
  TEST_ASSERT_EQUAL_INT16(265, parsed.power_watts);

  // Corrupt checksum rejected
  page19[12] ^= 0x01;
  TEST_ASSERT_EQUAL_UINT32(0, bridge.HandleFecNotification({page19.data(), 13},
                                                           {ibd.data(), ibd.size()}));

  // Invalid sentinels (cadence 0xFF, power 0xFFF) decode safely to 0
  std::array<uint8_t, 13> page19_inv = {0xA4, 0x09, 0x4E, 0x05, 0x19, 0x02, 0xFF,
                                        0x00, 0x00, 0xFF, 0x0F, 0x30, 0x00};
  page19_inv[12] = ComputeAntXorChecksum(page19_inv.data(), 12);
  TEST_ASSERT_EQUAL_UINT32(8, bridge.HandleFecNotification({page19_inv.data(), 13},
                                                           {ibd.data(), ibd.size()}));
  TEST_ASSERT_EQUAL_UINT16(0, bridge.LastCadenceRpmX2());
  TEST_ASSERT_EQUAL_INT16(0, bridge.LastPowerWatts());
}

void test_ftms_control_point_translation_to_tacx_fec() {
  TacxFecBridge bridge;

  // 1. Request Control (0x00) -> no FE-C command, FTMS success 0x80 0x00 0x01
  {
    const uint8_t req[1] = {0x00};
    const FtmsToTacxResult r = bridge.TranslateFtmsControlPoint({req, 1});
    TEST_ASSERT_FALSE(r.has_fec_command);
    TEST_ASSERT_TRUE(r.has_ftms_response);
    const uint8_t exp_resp[3] = {0x80, 0x00, 0x01};
    TEST_ASSERT_EQUAL_UINT8_ARRAY(exp_resp, r.ftms_response.data(), 3);
  }

  // 2. ERG Set Target Power (0x05) = 110 W -> SHIFTR golden Page 0x31 frame
  {
    const uint8_t req[3] = {0x05, 110, 0x00};
    const FtmsToTacxResult r = bridge.TranslateFtmsControlPoint({req, 3});
    TEST_ASSERT_TRUE(r.has_fec_command);
    const uint8_t exp_110w[13] = {0xA4, 0x09, 0x4E, 0x05, 0x31, 0xFF, 0xFF,
                                  0xFF, 0xFF, 0xFF, 0xB8, 0x01, 0x91};
    TEST_ASSERT_EQUAL_UINT8_ARRAY(exp_110w, r.fec_frame.data(), 13);
    const uint8_t exp_resp[3] = {0x80, 0x05, 0x01};
    TEST_ASSERT_EQUAL_UINT8_ARRAY(exp_resp, r.ftms_response.data(), 3);
  }

  // 3. SIM Set Indoor Bike Simulation (0x11): grade = -2.50% (-250 = 0xFF06 LE), crr = 0x32
  {
    const uint8_t req[7] = {0x11, 0x00, 0x00, 0x06, 0xFF, 0x32, 0x33};
    const FtmsToTacxResult r = bridge.TranslateFtmsControlPoint({req, 7});
    TEST_ASSERT_TRUE(r.has_fec_command);
    TEST_ASSERT_TRUE(ValidateTacxFecFrame({r.fec_frame.data(), r.fec_frame.size()}));
    TEST_ASSERT_EQUAL_HEX8(0x33, r.fec_frame[4]);
    // 20000 - 250 = 19750 = 0x4D26 LE
    TEST_ASSERT_EQUAL_HEX8(0x26, r.fec_frame[9]);
    TEST_ASSERT_EQUAL_HEX8(0x4D, r.fec_frame[10]);
    TEST_ASSERT_EQUAL_HEX8(0x32, r.fec_frame[11]);
    const uint8_t exp_resp[3] = {0x80, 0x11, 0x01};
    TEST_ASSERT_EQUAL_UINT8_ARRAY(exp_resp, r.ftms_response.data(), 3);
  }

  // 4. Reset (0x01) -> emits flat 0% grade reset frame
  {
    const uint8_t req[1] = {0x01};
    const FtmsToTacxResult r = bridge.TranslateFtmsControlPoint({req, 1});
    TEST_ASSERT_TRUE(r.has_fec_command);
    TEST_ASSERT_EQUAL_HEX8(0x33, r.fec_frame[4]);
    TEST_ASSERT_EQUAL_HEX8(0x20, r.fec_frame[9]);
    TEST_ASSERT_EQUAL_HEX8(0x4E, r.fec_frame[10]);
  }

  // 5. Unsupported opcode -> result 0x02
  {
    const uint8_t req[1] = {0x77};
    const FtmsToTacxResult r = bridge.TranslateFtmsControlPoint({req, 1});
    TEST_ASSERT_FALSE(r.has_fec_command);
    const uint8_t exp_resp[3] = {0x80, 0x77, 0x02};
    TEST_ASSERT_EQUAL_UINT8_ARRAY(exp_resp, r.ftms_response.data(), 3);
  }
}

}  // namespace

void RunTacxFecTests() {
  RUN_TEST(test_tacx_fec_shiftr_golden_control_frames);
  RUN_TEST(test_tacx_fec_telemetry_pages_to_ftms_ibd);
  RUN_TEST(test_ftms_control_point_translation_to_tacx_fec);
}
