#include <unity.h>

#include "dircon/uuid.h"

namespace {

using bikebridge::dircon::Uuid128;

void test_uuid16_wire_encoding_ftms() {
  const Uuid128 ftms = bikebridge::dircon::uuids::kServiceFtms;
  const uint8_t expected[16] = {
      0x00, 0x00, 0x18, 0x26, 0x00, 0x00, 0x10, 0x00,
      0x80, 0x00, 0x00, 0x80, 0x5F, 0x9B, 0x34, 0xFB,
  };
  TEST_ASSERT_EQUAL_UINT8_ARRAY(expected, ftms.bytes.data(), 16);
  TEST_ASSERT_TRUE(ftms.IsBluetoothSigBase());

  uint16_t uuid16 = 0;
  TEST_ASSERT_TRUE(ftms.TryToUuid16(uuid16));
  TEST_ASSERT_EQUAL_HEX16(0x1826, uuid16);
}

void test_uuid128_non_sig_rejected_for_short16() {
  // Tacx FEC-over-BLE custom 128-bit UUID: 6E40FEC1-B5A3-F393-E0A9-E50E24DCCA9E
  const Uuid128 custom = Uuid128::FromBytes({
      0x6E, 0x40, 0xFE, 0xC1, 0xB5, 0xA3, 0xF3, 0x93,
      0xE0, 0xA9, 0xE5, 0x0E, 0x24, 0xDC, 0xCA, 0x9E,
  });
  TEST_ASSERT_FALSE(custom.IsBluetoothSigBase());

  uint16_t uuid16 = 0xFFFF;
  TEST_ASSERT_FALSE(custom.TryToUuid16(uuid16));
  TEST_ASSERT_EQUAL_HEX16(0xFFFF, uuid16);

  char short_buf[8] = {};
  TEST_ASSERT_FALSE(custom.FormatShort16(short_buf, sizeof(short_buf)));

  char full_buf[40] = {};
  TEST_ASSERT_TRUE(custom.FormatFull(full_buf, sizeof(full_buf)));
  TEST_ASSERT_EQUAL_STRING("6E40FEC1-B5A3-F393-E0A9-E50E24DCCA9E", full_buf);
}

void test_uuid_string_formatting_and_bounds() {
  const Uuid128 hrs = bikebridge::dircon::uuids::kServiceHrs;

  char short_buf[5] = {};
  TEST_ASSERT_TRUE(hrs.FormatShort16(short_buf, sizeof(short_buf)));
  TEST_ASSERT_EQUAL_STRING("180d", short_buf);
  TEST_ASSERT_FALSE(hrs.FormatShort16(short_buf, 4));
  TEST_ASSERT_FALSE(hrs.FormatShort16(nullptr, 5));

  char full_buf[37] = {};
  TEST_ASSERT_TRUE(hrs.FormatFull(full_buf, sizeof(full_buf)));
  TEST_ASSERT_EQUAL_STRING("0000180D-0000-1000-8000-00805F9B34FB", full_buf);
  TEST_ASSERT_FALSE(hrs.FormatFull(full_buf, 36));
  TEST_ASSERT_FALSE(hrs.FormatFull(nullptr, 37));
}

}  // namespace

void RunDirconUuidTests() {
  RUN_TEST(test_uuid16_wire_encoding_ftms);
  RUN_TEST(test_uuid128_non_sig_rejected_for_short16);
  RUN_TEST(test_uuid_string_formatting_and_bounds);
}
