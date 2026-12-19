#include <unity.h>

#include <array>
#include <cstdint>

#include "dircon/protocol.h"

namespace {

using namespace bikebridge::dircon;

void test_header_big_endian_roundtrip() {
  FrameHeader in{};
  in.version = kProtocolVersion;
  in.message_id = static_cast<uint8_t>(MessageId::kReadCharacteristic);
  in.sequence_number = 0x2A;
  in.response_code = static_cast<uint8_t>(ResponseCode::kSuccess);
  in.payload_length = 0x0104;  // 260 bytes

  std::array<uint8_t, kHeaderSizeBytes> raw{};
  TEST_ASSERT_TRUE(EncodeHeader(in, {raw.data(), raw.size()}));
  const uint8_t expected[6] = {0x01, 0x03, 0x2A, 0x00, 0x01, 0x04};
  TEST_ASSERT_EQUAL_UINT8_ARRAY(expected, raw.data(), 6);

  FrameHeader out{};
  TEST_ASSERT_TRUE(DecodeHeader({raw.data(), raw.size()}, out));
  TEST_ASSERT_EQUAL_UINT8(in.version, out.version);
  TEST_ASSERT_EQUAL_UINT8(in.message_id, out.message_id);
  TEST_ASSERT_EQUAL_UINT8(in.sequence_number, out.sequence_number);
  TEST_ASSERT_EQUAL_UINT8(in.response_code, out.response_code);
  TEST_ASSERT_EQUAL_UINT16(in.payload_length, out.payload_length);

  // Buffer-too-small guard
  TEST_ASSERT_FALSE(EncodeHeader(in, {raw.data(), 5}));
  TEST_ASSERT_FALSE(DecodeHeader({raw.data(), 5}, out));
}

void test_ble_to_dircon_property_conversion() {
  // BLE GATT: Read=0x02, WriteNoResp=0x04, Write=0x08, Notify=0x10, Indicate=0x20
  TEST_ASSERT_EQUAL_HEX8(char_prop::kRead, char_prop::FromBleGattProperties(0x02));
  TEST_ASSERT_EQUAL_HEX8(char_prop::kWrite, char_prop::FromBleGattProperties(0x04));
  TEST_ASSERT_EQUAL_HEX8(char_prop::kWrite, char_prop::FromBleGattProperties(0x08));
  TEST_ASSERT_EQUAL_HEX8(char_prop::kNotify, char_prop::FromBleGattProperties(0x10));
  TEST_ASSERT_EQUAL_HEX8(char_prop::kIndicate, char_prop::FromBleGattProperties(0x20));
  // FTMS Control Point (Write + Indicate)
  TEST_ASSERT_EQUAL_HEX8(char_prop::kWrite | char_prop::kIndicate,
                         char_prop::FromBleGattProperties(0x08 | 0x20));
  // Broadcast/Signed/Extended bits ignored
  TEST_ASSERT_EQUAL_HEX8(0x00, char_prop::FromBleGattProperties(0x01 | 0x40 | 0x80));
}

void test_discover_characteristics_golden_wire_encoding() {
  const CharacteristicDescriptor chars[2] = {
      {uuids::kCharIndoorBikeData, char_prop::kNotify},
      {uuids::kCharFtmsControlPoint, char_prop::kWrite | char_prop::kIndicate},
  };
  std::array<uint8_t, 128> out{};
  const std::size_t n =
      EncodeDiscoverCharacteristicsResponse(7, uuids::kServiceFtms, chars, 2, {out.data(), out.size()});

  // 6-byte header + 16-byte service UUID + 2 * (16-byte char UUID + 1-byte props) = 56 bytes
  TEST_ASSERT_EQUAL_UINT32(56, n);
  TEST_ASSERT_EQUAL_HEX8(0x01, out[0]);  // version
  TEST_ASSERT_EQUAL_HEX8(0x02, out[1]);  // Discover Characteristics
  TEST_ASSERT_EQUAL_HEX8(0x07, out[2]);  // seq
  TEST_ASSERT_EQUAL_HEX8(0x00, out[3]);  // success
  TEST_ASSERT_EQUAL_HEX8(0x00, out[4]);  // length high (50 = 0x0032)
  TEST_ASSERT_EQUAL_HEX8(0x32, out[5]);  // length low
  // Service UUID (0x1826) at offset 6..21
  TEST_ASSERT_EQUAL_HEX8(0x18, out[8]);
  TEST_ASSERT_EQUAL_HEX8(0x26, out[9]);
  // Char #1 (0x2AD2) at offset 22..37, props at 38
  TEST_ASSERT_EQUAL_HEX8(0x2A, out[24]);
  TEST_ASSERT_EQUAL_HEX8(0xD2, out[25]);
  TEST_ASSERT_EQUAL_HEX8(char_prop::kNotify, out[38]);
  // Char #2 (0x2AD9) at offset 39..54, props at 55
  TEST_ASSERT_EQUAL_HEX8(0x2A, out[41]);
  TEST_ASSERT_EQUAL_HEX8(0xD9, out[42]);
  TEST_ASSERT_EQUAL_HEX8(char_prop::kWrite | char_prop::kIndicate, out[55]);

  // Undersized output buffer fails cleanly
  TEST_ASSERT_EQUAL_UINT32(0, EncodeDiscoverCharacteristicsResponse(7, uuids::kServiceFtms, chars, 2,
                                                                    {out.data(), 55}));
}

void test_frame_decoder_one_byte_chunks_and_coalesced_frames() {
  std::array<uint8_t, 64> f1_buf{};
  const uint8_t hr_val[2] = {0x00, 0x92};  // 146 BPM
  const std::size_t f1_len =
      EncodeUnsolicitedNotification(uuids::kCharHeartRateMeasurement, {hr_val, 2},
                                    {f1_buf.data(), f1_buf.size()});
  TEST_ASSERT_EQUAL_UINT32(24, f1_len);

  std::array<uint8_t, 16> f2_buf{};
  const std::size_t f2_len =
      EncodeErrorResponse(static_cast<uint8_t>(MessageId::kDiscoverCharacteristics), 9,
                          ResponseCode::kServiceNotFound, {f2_buf.data(), f2_buf.size()});
  TEST_ASSERT_EQUAL_UINT32(6, f2_len);

  // 1-byte-at-a-time streaming for Frame 1
  FrameDecoder decoder;
  DecodedFrame decoded{};
  for (std::size_t i = 0; i < f1_len - 1; ++i) {
    TEST_ASSERT_EQUAL_UINT32(1, decoder.Push({f1_buf.data() + i, 1}));
    TEST_ASSERT_EQUAL_INT(DecodeStatus::kIncomplete, decoder.NextFrame(decoded));
  }
  TEST_ASSERT_EQUAL_UINT32(1, decoder.Push({f1_buf.data() + (f1_len - 1), 1}));
  TEST_ASSERT_EQUAL_INT(DecodeStatus::kOk, decoder.NextFrame(decoded));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(MessageId::kUnsolicitedCharacteristicNotification),
                          decoded.header.message_id);
  TEST_ASSERT_EQUAL_UINT8(0, decoded.header.sequence_number);
  TEST_ASSERT_EQUAL_UINT16(18, decoded.header.payload_length);
  TEST_ASSERT_EQUAL_UINT32(18, decoded.payload.size);
  TEST_ASSERT_EQUAL_HEX8(0x92, decoded.payload.data[17]);

  // Coalesced push of Frame 1 + Frame 2 in one chunk
  std::array<uint8_t, 64> combined{};
  for (std::size_t i = 0; i < f1_len; ++i) {
    combined[i] = f1_buf[i];
  }
  for (std::size_t i = 0; i < f2_len; ++i) {
    combined[f1_len + i] = f2_buf[i];
  }
  TEST_ASSERT_EQUAL_UINT32(f1_len + f2_len, decoder.Push({combined.data(), f1_len + f2_len}));

  TEST_ASSERT_EQUAL_INT(DecodeStatus::kOk, decoder.NextFrame(decoded));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(MessageId::kUnsolicitedCharacteristicNotification),
                          decoded.header.message_id);

  TEST_ASSERT_EQUAL_INT(DecodeStatus::kOk, decoder.NextFrame(decoded));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(MessageId::kDiscoverCharacteristics),
                          decoded.header.message_id);
  TEST_ASSERT_EQUAL_UINT8(9, decoded.header.sequence_number);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(ResponseCode::kServiceNotFound),
                          decoded.header.response_code);
  TEST_ASSERT_EQUAL_UINT16(0, decoded.header.payload_length);

  TEST_ASSERT_EQUAL_INT(DecodeStatus::kIncomplete, decoder.NextFrame(decoded));
  TEST_ASSERT_EQUAL_UINT32(0, decoder.BufferedBytes());
}

void test_frame_decoder_rejects_oversized_payload() {
  const uint8_t bad_header[6] = {0x01, 0x04, 0x01, 0x00, 0x02, 0x01};  // length = 513 > 512
  FrameDecoder decoder;
  DecodedFrame decoded{};
  TEST_ASSERT_EQUAL_UINT32(6, decoder.Push({bad_header, 6}));
  TEST_ASSERT_EQUAL_INT(DecodeStatus::kPayloadTooLarge, decoder.NextFrame(decoded));
  TEST_ASSERT_EQUAL_UINT32(0, decoder.BufferedBytes());
}

void test_request_payload_decoders() {
  std::array<uint8_t, 17> enable_payload{};
  for (std::size_t i = 0; i < 16; ++i) {
    enable_payload[i] = uuids::kCharIndoorBikeData.bytes[i];
  }
  enable_payload[16] = 0x01;

  Uuid128 uuid{};
  bool enable = false;
  TEST_ASSERT_TRUE(DecodeEnableNotificationsRequest({enable_payload.data(), 17}, uuid, enable));
  TEST_ASSERT_TRUE(uuid == uuids::kCharIndoorBikeData);
  TEST_ASSERT_TRUE(enable);

  enable_payload[16] = 0x00;
  TEST_ASSERT_TRUE(DecodeEnableNotificationsRequest({enable_payload.data(), 17}, uuid, enable));
  TEST_ASSERT_FALSE(enable);
  TEST_ASSERT_FALSE(DecodeEnableNotificationsRequest({enable_payload.data(), 16}, uuid, enable));

  // Write request with 3-byte FTMS target power command (0x05, 200W LE = 0xC8, 0x00)
  std::array<uint8_t, 19> write_payload{};
  for (std::size_t i = 0; i < 16; ++i) {
    write_payload[i] = uuids::kCharFtmsControlPoint.bytes[i];
  }
  write_payload[16] = 0x05;
  write_payload[17] = 0xC8;
  write_payload[18] = 0x00;

  ConstByteSpan value{};
  TEST_ASSERT_TRUE(DecodeWriteRequest({write_payload.data(), 19}, uuid, value));
  TEST_ASSERT_TRUE(uuid == uuids::kCharFtmsControlPoint);
  TEST_ASSERT_EQUAL_UINT32(3, value.size);
  TEST_ASSERT_EQUAL_HEX8(0x05, value.data[0]);
  TEST_ASSERT_EQUAL_HEX8(0xC8, value.data[1]);
  TEST_ASSERT_EQUAL_HEX8(0x00, value.data[2]);
}

}  // namespace

void RunDirconProtocolTests() {
  RUN_TEST(test_header_big_endian_roundtrip);
  RUN_TEST(test_ble_to_dircon_property_conversion);
  RUN_TEST(test_discover_characteristics_golden_wire_encoding);
  RUN_TEST(test_frame_decoder_one_byte_chunks_and_coalesced_frames);
  RUN_TEST(test_frame_decoder_rejects_oversized_payload);
  RUN_TEST(test_request_payload_decoders);
}
