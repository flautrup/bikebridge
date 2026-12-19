#include <unity.h>

#include <array>
#include <cstdint>
#include <cstring>

#include "dircon/gatt_table.h"
#include "dircon/mdns_format.h"
#include "dircon/protocol.h"
#include "dircon/session.h"

namespace {

using namespace bikebridge::dircon;

GattTable MakeNeo2tAndWahooHrTable() {
  GattTable table;
  // Tacx Neo 2T FTMS (0x1826)
  TEST_ASSERT_TRUE(table.AddService(uuids::kServiceFtms));
  const uint8_t ftms_features[8] = {0x02, 0x44, 0x00, 0x00, 0x0C, 0xE0, 0x00, 0x00};
  TEST_ASSERT_TRUE(table.AddCharacteristic(uuids::kServiceFtms, uuids::kCharFtmsFeature,
                                           char_prop::kRead, {ftms_features, 8}));
  TEST_ASSERT_TRUE(table.AddCharacteristic(uuids::kServiceFtms, uuids::kCharIndoorBikeData,
                                           char_prop::kNotify));
  TEST_ASSERT_TRUE(table.AddCharacteristic(uuids::kServiceFtms, uuids::kCharFtmsControlPoint,
                                           char_prop::kWrite | char_prop::kIndicate));
  TEST_ASSERT_TRUE(table.AddCharacteristic(uuids::kServiceFtms, uuids::kCharFtmsStatus,
                                           char_prop::kNotify));

  // Wahoo HR Strap HRS (0x180D)
  TEST_ASSERT_TRUE(table.AddService(uuids::kServiceHrs));
  TEST_ASSERT_TRUE(table.AddCharacteristic(uuids::kServiceHrs, uuids::kCharHeartRateMeasurement,
                                           char_prop::kNotify));
  const uint8_t chest_loc[1] = {0x01};  // Chest
  TEST_ASSERT_TRUE(table.AddCharacteristic(uuids::kServiceHrs, uuids::kCharBodySensorLocation,
                                           char_prop::kRead, {chest_loc, 1}));
  return table;
}

DecodedFrame DecodeResponseBuffer(const uint8_t* data, std::size_t len, FrameDecoder& decoder) {
  decoder.Reset();
  TEST_ASSERT_EQUAL_UINT32(len, decoder.Push({data, len}));
  DecodedFrame frame{};
  TEST_ASSERT_EQUAL_INT(DecodeStatus::kOk, decoder.NextFrame(frame));
  return frame;
}

struct MockBridgeCtx {
  bool reject_writes = false;
  int write_count = 0;
  uint8_t last_write_opcode = 0;
  int notify_change_count = 0;
  bool last_notify_enabled = false;
  Uuid128 last_notify_uuid{};
};

bool OnWriteHook(void* ctx, const Uuid128& char_uuid, ConstByteSpan value, ByteSpan out_response,
                 std::size_t& out_response_len) {
  (void)char_uuid;
  (void)out_response;
  auto* bridge = static_cast<MockBridgeCtx*>(ctx);
  bridge->write_count++;
  if (value.size > 0) {
    bridge->last_write_opcode = value.data[0];
  }
  out_response_len = 0;
  return !bridge->reject_writes;
}

void OnNotifyChangeHook(void* ctx, const Uuid128& char_uuid, bool enabled) {
  auto* bridge = static_cast<MockBridgeCtx*>(ctx);
  bridge->notify_change_count++;
  bridge->last_notify_uuid = char_uuid;
  bridge->last_notify_enabled = enabled;
}

void test_zwift_style_ftms_and_hrs_full_handshake() {
  GattTable table = MakeNeo2tAndWahooHrTable();
  MockBridgeCtx ctx{};
  SessionCallbacks cbs{};
  cbs.user_ctx = &ctx;
  cbs.on_write = OnWriteHook;
  cbs.on_notify_change = OnNotifyChangeHook;

  Session session(table, cbs);
  std::array<uint8_t, kMaxFrameBytes> resp_buf{};
  FrameDecoder resp_decoder;

  // 1. Discover Services
  {
    DecodedFrame req{};
    req.header = {kProtocolVersion, static_cast<uint8_t>(MessageId::kDiscoverServices), 1, 0, 0};
    const std::size_t n = session.HandleFrame(req, {resp_buf.data(), resp_buf.size()});
    TEST_ASSERT_EQUAL_UINT32(6 + 32, n);

    DecodedFrame resp = DecodeResponseBuffer(resp_buf.data(), n, resp_decoder);
    TEST_ASSERT_EQUAL_UINT8(1, resp.header.sequence_number);
    TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(ResponseCode::kSuccess),
                            resp.header.response_code);
    TEST_ASSERT_EQUAL_UINT16(32, resp.header.payload_length);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(uuids::kServiceFtms.bytes.data(), resp.payload.data, 16);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(uuids::kServiceHrs.bytes.data(), resp.payload.data + 16, 16);
  }

  // 2. Discover Characteristics for FTMS (4 characteristics)
  {
    DecodedFrame req{};
    req.header = {kProtocolVersion, static_cast<uint8_t>(MessageId::kDiscoverCharacteristics), 2, 0,
                  16};
    req.payload = {uuids::kServiceFtms.bytes.data(), 16};
    const std::size_t n = session.HandleFrame(req, {resp_buf.data(), resp_buf.size()});
    TEST_ASSERT_EQUAL_UINT32(6 + 16 + 4 * 17, n);

    DecodedFrame resp = DecodeResponseBuffer(resp_buf.data(), n, resp_decoder);
    TEST_ASSERT_EQUAL_UINT8(2, resp.header.sequence_number);
    TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(ResponseCode::kSuccess),
                            resp.header.response_code);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(uuids::kServiceFtms.bytes.data(), resp.payload.data, 16);
    // Verify 3rd char is FTMS Control Point with Write | Indicate
    TEST_ASSERT_EQUAL_UINT8_ARRAY(uuids::kCharFtmsControlPoint.bytes.data(),
                                  resp.payload.data + 16 + 2 * 17, 16);
    TEST_ASSERT_EQUAL_HEX8(char_prop::kWrite | char_prop::kIndicate,
                           resp.payload.data[16 + 2 * 17 + 16]);
  }

  // 3. Read FTMS Feature (0x2ACC)
  {
    DecodedFrame req{};
    req.header = {kProtocolVersion, static_cast<uint8_t>(MessageId::kReadCharacteristic), 3, 0, 16};
    req.payload = {uuids::kCharFtmsFeature.bytes.data(), 16};
    const std::size_t n = session.HandleFrame(req, {resp_buf.data(), resp_buf.size()});
    TEST_ASSERT_EQUAL_UINT32(6 + 16 + 8, n);

    DecodedFrame resp = DecodeResponseBuffer(resp_buf.data(), n, resp_decoder);
    TEST_ASSERT_EQUAL_UINT8(3, resp.header.sequence_number);
    TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(ResponseCode::kSuccess),
                            resp.header.response_code);
    TEST_ASSERT_EQUAL_HEX8(0x02, resp.payload.data[16]);
    TEST_ASSERT_EQUAL_HEX8(0x44, resp.payload.data[17]);
  }

  // 4. Enable notifications on FTMS Control Point (INDICATE) and Heart Rate Measurement (NOTIFY)
  {
    std::array<uint8_t, 17> enable_cp{};
    std::memcpy(enable_cp.data(), uuids::kCharFtmsControlPoint.bytes.data(), 16);
    enable_cp[16] = 1;

    DecodedFrame req{};
    req.header = {kProtocolVersion,
                  static_cast<uint8_t>(MessageId::kEnableCharacteristicNotifications), 4, 0, 17};
    req.payload = {enable_cp.data(), 17};
    const std::size_t n = session.HandleFrame(req, {resp_buf.data(), resp_buf.size()});
    TEST_ASSERT_EQUAL_UINT32(6 + 16, n);
    TEST_ASSERT_TRUE(session.IsSubscribed(uuids::kCharFtmsControlPoint));
    TEST_ASSERT_EQUAL_INT(1, ctx.notify_change_count);
    TEST_ASSERT_TRUE(ctx.last_notify_enabled);
    TEST_ASSERT_TRUE(ctx.last_notify_uuid == uuids::kCharFtmsControlPoint);
  }

  // 5. Write FTMS Control Point (0x00 Request Control)
  {
    std::array<uint8_t, 17> write_cp{};
    std::memcpy(write_cp.data(), uuids::kCharFtmsControlPoint.bytes.data(), 16);
    write_cp[16] = 0x00;

    DecodedFrame req{};
    req.header = {kProtocolVersion, static_cast<uint8_t>(MessageId::kWriteCharacteristic), 5, 0,
                  17};
    req.payload = {write_cp.data(), 17};
    const std::size_t n = session.HandleFrame(req, {resp_buf.data(), resp_buf.size()});
    TEST_ASSERT_EQUAL_UINT32(6 + 16, n);
    TEST_ASSERT_EQUAL_INT(1, ctx.write_count);
    TEST_ASSERT_EQUAL_HEX8(0x00, ctx.last_write_opcode);
  }

  // 6. Unsolicited Notification gating: HR not subscribed yet -> 0 bytes; Control Point -> sent
  {
    const uint8_t hr_val[2] = {0x00, 0x8C};
    TEST_ASSERT_EQUAL_UINT32(0, session.BuildNotification(uuids::kCharHeartRateMeasurement,
                                                          {hr_val, 2},
                                                          {resp_buf.data(), resp_buf.size()}));

    const uint8_t cp_ind[3] = {0x80, 0x00, 0x01};  // Response Code: Request Control -> Success
    const std::size_t n = session.BuildNotification(uuids::kCharFtmsControlPoint, {cp_ind, 3},
                                                    {resp_buf.data(), resp_buf.size()});
    TEST_ASSERT_EQUAL_UINT32(6 + 16 + 3, n);
    DecodedFrame notif = DecodeResponseBuffer(resp_buf.data(), n, resp_decoder);
    TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(MessageId::kUnsolicitedCharacteristicNotification),
                            notif.header.message_id);
    TEST_ASSERT_EQUAL_UINT8(0, notif.header.sequence_number);
    TEST_ASSERT_EQUAL_HEX8(0x80, notif.payload.data[16]);
    TEST_ASSERT_EQUAL_HEX8(0x01, notif.payload.data[18]);
  }

  // 7. Reset clears subscriptions
  session.Reset();
  TEST_ASSERT_FALSE(session.IsSubscribed(uuids::kCharFtmsControlPoint));
}

void test_session_error_codes_and_permissions() {
  GattTable table = MakeNeo2tAndWahooHrTable();
  MockBridgeCtx ctx{};
  ctx.reject_writes = true;
  SessionCallbacks cbs{};
  cbs.user_ctx = &ctx;
  cbs.on_write = OnWriteHook;

  Session session(table, cbs);
  std::array<uint8_t, 64> resp_buf{};
  FrameDecoder decoder;

  auto assert_error = [&](const DecodedFrame& req, ResponseCode expected_code) {
    const std::size_t n = session.HandleFrame(req, {resp_buf.data(), resp_buf.size()});
    TEST_ASSERT_EQUAL_UINT32(6, n);
    DecodedFrame resp = DecodeResponseBuffer(resp_buf.data(), n, decoder);
    TEST_ASSERT_EQUAL_UINT8(req.header.message_id, resp.header.message_id);
    TEST_ASSERT_EQUAL_UINT8(req.header.sequence_number, resp.header.sequence_number);
    TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(expected_code), resp.header.response_code);
    TEST_ASSERT_EQUAL_UINT16(0, resp.header.payload_length);
  };

  // Unknown protocol version -> 0x07
  {
    DecodedFrame req{};
    req.header = {0x02, static_cast<uint8_t>(MessageId::kDiscoverServices), 10, 0, 0};
    assert_error(req, ResponseCode::kUnknownProtocol);
  }

  // Unknown message type -> 0x01
  {
    DecodedFrame req{};
    req.header = {kProtocolVersion, 0x07, 11, 0, 0};
    assert_error(req, ResponseCode::kUnknownMessageType);
  }

  // Service not found -> 0x03
  {
    DecodedFrame req{};
    req.header = {kProtocolVersion, static_cast<uint8_t>(MessageId::kDiscoverCharacteristics), 12, 0,
                  16};
    req.payload = {uuids::kServiceBas.bytes.data(), 16};
    assert_error(req, ResponseCode::kServiceNotFound);
  }

  // Characteristic not found -> 0x04
  {
    DecodedFrame req{};
    req.header = {kProtocolVersion, static_cast<uint8_t>(MessageId::kReadCharacteristic), 13, 0,
                  16};
    req.payload = {uuids::kCharBatteryLevel.bytes.data(), 16};
    assert_error(req, ResponseCode::kCharacteristicNotFound);
  }

  // Operation not supported: reading a notify-only characteristic -> 0x05
  {
    DecodedFrame req{};
    req.header = {kProtocolVersion, static_cast<uint8_t>(MessageId::kReadCharacteristic), 14, 0,
                  16};
    req.payload = {uuids::kCharIndoorBikeData.bytes.data(), 16};
    assert_error(req, ResponseCode::kCharacteristicOperationNotSupported);
  }

  // Operation not supported: enabling notifications on a read-only characteristic -> 0x05
  {
    std::array<uint8_t, 17> payload{};
    std::memcpy(payload.data(), uuids::kCharBodySensorLocation.bytes.data(), 16);
    payload[16] = 1;
    DecodedFrame req{};
    req.header = {kProtocolVersion,
                  static_cast<uint8_t>(MessageId::kEnableCharacteristicNotifications), 15, 0, 17};
    req.payload = {payload.data(), 17};
    assert_error(req, ResponseCode::kCharacteristicOperationNotSupported);
  }

  // Write failed via callback -> 0x06
  {
    std::array<uint8_t, 17> payload{};
    std::memcpy(payload.data(), uuids::kCharFtmsControlPoint.bytes.data(), 16);
    payload[16] = 0x05;
    DecodedFrame req{};
    req.header = {kProtocolVersion, static_cast<uint8_t>(MessageId::kWriteCharacteristic), 16, 0,
                  17};
    req.payload = {payload.data(), 17};
    assert_error(req, ResponseCode::kCharacteristicWriteFailed);
  }

  // Malformed payload length -> 0x02 (Unexpected Error)
  {
    DecodedFrame req{};
    req.header = {kProtocolVersion, static_cast<uint8_t>(MessageId::kReadCharacteristic), 17, 0, 4};
    const uint8_t trunc[4] = {1, 2, 3, 4};
    req.payload = {trunc, 4};
    assert_error(req, ResponseCode::kUnexpectedError);
  }
}

void test_gatt_table_capacity_and_updates() {
  GattTable table;
  TEST_ASSERT_TRUE(table.AddService(uuids::kServiceHrs));
  // Duplicate service rejected
  TEST_ASSERT_FALSE(table.AddService(uuids::kServiceHrs));
  // Characteristic for unregistered service rejected
  TEST_ASSERT_FALSE(table.AddCharacteristic(uuids::kServiceFtms, uuids::kCharFtmsFeature,
                                            char_prop::kRead));

  const uint8_t initial[1] = {0x01};
  TEST_ASSERT_TRUE(table.AddCharacteristic(uuids::kServiceHrs, uuids::kCharBodySensorLocation,
                                           char_prop::kRead, {initial, 1}));
  // Duplicate characteristic rejected
  TEST_ASSERT_FALSE(table.AddCharacteristic(uuids::kServiceHrs, uuids::kCharBodySensorLocation,
                                            char_prop::kRead));

  // Value update works and rejects oversized values
  const uint8_t updated[1] = {0x02};
  TEST_ASSERT_TRUE(table.SetCharacteristicValue(uuids::kCharBodySensorLocation, {updated, 1}));
  const CharacteristicEntry* entry = table.FindCharacteristic(uuids::kCharBodySensorLocation);
  TEST_ASSERT_NOT_NULL(entry);
  TEST_ASSERT_EQUAL_UINT32(1, entry->value_length);
  TEST_ASSERT_EQUAL_HEX8(0x02, entry->value[0]);

  std::array<uint8_t, CharacteristicEntry::kMaxValueBytes + 1> too_big{};
  TEST_ASSERT_FALSE(
      table.SetCharacteristicValue(uuids::kCharBodySensorLocation, {too_big.data(), too_big.size()}));
}

void test_mdns_txt_formatters() {
  GattTable empty;
  char buf[128] = {};
  TEST_ASSERT_TRUE(FormatBleServiceUuids(empty, MdnsUuidFormat::kShort16Bit, buf, sizeof(buf)));
  TEST_ASSERT_EQUAL_STRING("", buf);

  GattTable table = MakeNeo2tAndWahooHrTable();
  TEST_ASSERT_TRUE(FormatBleServiceUuids(table, MdnsUuidFormat::kShort16Bit, buf, sizeof(buf)));
  TEST_ASSERT_EQUAL_STRING("1826,180d", buf);

  TEST_ASSERT_TRUE(FormatBleServiceUuids(table, MdnsUuidFormat::kFull128Bit, buf, sizeof(buf)));
  TEST_ASSERT_EQUAL_STRING(
      "00001826-0000-1000-8000-00805F9B34FB,0000180D-0000-1000-8000-00805F9B34FB", buf);

  // Custom 128-bit service falls back to full UUID even in kShort16Bit mode
  const Uuid128 tacx_fec = Uuid128::FromBytes({
      0x6E, 0x40, 0xFE, 0xC1, 0xB5, 0xA3, 0xF3, 0x93,
      0xE0, 0xA9, 0xE5, 0x0E, 0x24, 0xDC, 0xCA, 0x9E,
  });
  TEST_ASSERT_TRUE(table.AddService(tacx_fec));
  TEST_ASSERT_TRUE(FormatBleServiceUuids(table, MdnsUuidFormat::kShort16Bit, buf, sizeof(buf)));
  TEST_ASSERT_EQUAL_STRING("1826,180d,6E40FEC1-B5A3-F393-E0A9-E50E24DCCA9E", buf);

  // Buffer overflow protection
  char tiny[6] = {};
  TEST_ASSERT_FALSE(FormatBleServiceUuids(table, MdnsUuidFormat::kShort16Bit, tiny, sizeof(tiny)));

  // MAC address formatting
  const std::array<uint8_t, 6> mac = {0x84, 0xFC, 0xE6, 0xB3, 0xFA, 0x38};
  char mac_buf[kMacAddressStringCap] = {};
  TEST_ASSERT_TRUE(FormatMacAddress(mac, mac_buf, sizeof(mac_buf)));
  TEST_ASSERT_EQUAL_STRING("84-FC-E6-B3-FA-38", mac_buf);
  TEST_ASSERT_FALSE(FormatMacAddress(mac, mac_buf, kMacAddressStringCap - 1));
  TEST_ASSERT_FALSE(FormatMacAddress(mac, nullptr, kMacAddressStringCap));
}

void test_session_48_char_mask_and_128b_dynamic_io() {
  GattTable table;
  for (uint16_t s = 0; s < 10; ++s) {
    const Uuid128 svc = Uuid128::FromUuid16(static_cast<uint16_t>(0xA000 + s));
    TEST_ASSERT_TRUE(table.AddService(svc));
    for (uint16_t c = 0; c < 4; ++c) {
      const Uuid128 chr = Uuid128::FromUuid16(static_cast<uint16_t>(0xB000 + s * 16 + c));
      TEST_ASSERT_TRUE(table.AddCharacteristic(
          svc, chr, char_prop::kRead | char_prop::kWrite | char_prop::kNotify));
    }
  }
  // 40 characteristics added; index 39 tests bit >= 32 in uint64_t subscribed_mask_.
  const Uuid128 high_char = Uuid128::FromUuid16(static_cast<uint16_t>(0xB000 + 9 * 16 + 3));
  std::size_t high_idx = 0;
  TEST_ASSERT_NOT_NULL(table.FindCharacteristic(high_char, &high_idx));
  TEST_ASSERT_EQUAL_UINT32(39, high_idx);

  SessionCallbacks cbs{};
  cbs.on_read = [](void* ctx, const Uuid128& uuid, ByteSpan out, std::size_t& out_len) {
    (void)ctx;
    (void)uuid;
    if (out.size < 100) {
      return false;
    }
    for (std::size_t i = 0; i < 100; ++i) {
      out.data[i] = static_cast<uint8_t>(i);
    }
    out_len = 100;
    return true;
  };
  cbs.on_write = [](void* ctx, const Uuid128& uuid, ConstByteSpan val, ByteSpan out,
                    std::size_t& out_len) {
    (void)ctx;
    (void)uuid;
    if (val.size > out.size) {
      return false;
    }
    std::memcpy(out.data, val.data, val.size);
    out_len = val.size;
    return true;
  };

  Session session(table, cbs);
  std::array<uint8_t, kMaxFrameBytes> resp_buf{};
  FrameDecoder decoder;

  // Enable notifications on index 39 (> 31).
  std::array<uint8_t, 17> enable_payload{};
  std::memcpy(enable_payload.data(), high_char.bytes.data(), 16);
  enable_payload[16] = 1;
  DecodedFrame enable_req{};
  enable_req.header = {kProtocolVersion,
                       static_cast<uint8_t>(MessageId::kEnableCharacteristicNotifications), 1, 0,
                       17};
  enable_req.payload = {enable_payload.data(), enable_payload.size()};
  TEST_ASSERT_EQUAL_UINT32(6 + 16,
                           session.HandleFrame(enable_req, {resp_buf.data(), resp_buf.size()}));
  TEST_ASSERT_TRUE(session.IsSubscribed(high_char));

  // Unsolicited 100-byte notification on index 39 succeeds.
  std::array<uint8_t, 100> notif_data{};
  notif_data[0] = 0x52;
  notif_data[99] = 0x99;
  const std::size_t notif_len = session.BuildNotification(
      high_char, {notif_data.data(), notif_data.size()}, {resp_buf.data(), resp_buf.size()});
  TEST_ASSERT_EQUAL_UINT32(6 + 16 + 100, notif_len);

  // 100-byte dynamic read succeeds.
  DecodedFrame read_req{};
  read_req.header = {kProtocolVersion, static_cast<uint8_t>(MessageId::kReadCharacteristic), 2, 0,
                     16};
  read_req.payload = {high_char.bytes.data(), 16};
  const std::size_t read_n = session.HandleFrame(read_req, {resp_buf.data(), resp_buf.size()});
  TEST_ASSERT_EQUAL_UINT32(6 + 16 + 100, read_n);
  DecodedFrame read_resp = DecodeResponseBuffer(resp_buf.data(), read_n, decoder);
  TEST_ASSERT_EQUAL_UINT8(0, read_resp.payload.data[16]);
  TEST_ASSERT_EQUAL_UINT8(99, read_resp.payload.data[16 + 99]);

  // 96-byte dynamic write echoes back cleanly.
  std::array<uint8_t, 16 + 96> write_payload{};
  std::memcpy(write_payload.data(), high_char.bytes.data(), 16);
  write_payload[16] = 0xAA;
  write_payload[16 + 95] = 0x55;
  DecodedFrame write_req{};
  write_req.header = {kProtocolVersion, static_cast<uint8_t>(MessageId::kWriteCharacteristic), 3, 0,
                      static_cast<uint16_t>(write_payload.size())};
  write_req.payload = {write_payload.data(), write_payload.size()};
  const std::size_t write_n = session.HandleFrame(write_req, {resp_buf.data(), resp_buf.size()});
  TEST_ASSERT_EQUAL_UINT32(6 + 16 + 96, write_n);
}

}  // namespace

void RunDirconSessionTests() {
  RUN_TEST(test_zwift_style_ftms_and_hrs_full_handshake);
  RUN_TEST(test_session_error_codes_and_permissions);
  RUN_TEST(test_gatt_table_capacity_and_updates);
  RUN_TEST(test_mdns_txt_formatters);
  RUN_TEST(test_session_48_char_mask_and_128b_dynamic_io);
}
