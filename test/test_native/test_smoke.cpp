#include <unity.h>

#include "board_esp32_2424s012c.h"
#include "bridge_core/bridge_state.h"
#include "dircon/protocol.h"

void setUp() {}
void tearDown() {}

void test_dircon_constants() {
  TEST_ASSERT_EQUAL_UINT16(36866, bikebridge::dircon::kDefaultTcpPort);
  TEST_ASSERT_EQUAL_UINT8(0x01, bikebridge::dircon::kProtocolVersion);
  TEST_ASSERT_EQUAL_UINT32(6, bikebridge::dircon::kHeaderSizeBytes);
  TEST_ASSERT_TRUE(bikebridge::dircon::IsSupportedVersion(0x01));
  TEST_ASSERT_FALSE(bikebridge::dircon::IsSupportedVersion(0x02));
}

void test_bridge_state_names() {
  TEST_ASSERT_EQUAL_STRING(
      "IDLE", bikebridge::core::BridgeStateName(bikebridge::core::BridgeState::kIdle));
  TEST_ASSERT_EQUAL_STRING(
      "BRIDGING", bikebridge::core::BridgeStateName(bikebridge::core::BridgeState::kBridging));
}

void test_board_pinout_constants() {
  using namespace bikebridge::board;
  TEST_ASSERT_EQUAL_INT16(240, kDisplayWidth);
  TEST_ASSERT_EQUAL_INT16(240, kDisplayHeight);
  TEST_ASSERT_EQUAL_INT8(6, kLcdSclkPin);
  TEST_ASSERT_EQUAL_INT8(7, kLcdMosiPin);
  TEST_ASSERT_EQUAL_INT8(8, kLcdMisoPin);
  TEST_ASSERT_EQUAL_INT8(10, kLcdCsPin);
  TEST_ASSERT_EQUAL_INT8(2, kLcdDcPin);
  TEST_ASSERT_EQUAL_INT8(-1, kLcdRstPin);
  TEST_ASSERT_EQUAL_INT8(3, kLcdBacklightPin);
  TEST_ASSERT_EQUAL_UINT32(80'000'000, kLcdSpiFreqWriteHz);
  TEST_ASSERT_EQUAL_UINT32(20'000'000, kLcdSpiFreqReadHz);

  TEST_ASSERT_EQUAL_UINT8(0x15, kTouchI2cAddress);
  TEST_ASSERT_EQUAL_INT8(4, kTouchSdaPin);
  TEST_ASSERT_EQUAL_INT8(5, kTouchSclPin);
  TEST_ASSERT_EQUAL_INT8(0, kTouchIntPin);
  TEST_ASSERT_EQUAL_INT8(1, kTouchRstPin);
}

void RunDirconUuidTests();
void RunDirconProtocolTests();
void RunDirconSessionTests();
void RunMockTrainerTests();
void RunBleBridgeCoreTests();
void RunTacxFecTests();
void RunUiModelTests();
void RunGattMirrorTests();
void RunWifiConfigTests();

int main(int argc, char** argv) {
  (void)argc;
  (void)argv;
  UNITY_BEGIN();
  RUN_TEST(test_dircon_constants);
  RUN_TEST(test_bridge_state_names);
  RUN_TEST(test_board_pinout_constants);
  RunDirconUuidTests();
  RunDirconProtocolTests();
  RunDirconSessionTests();
  RunMockTrainerTests();
  RunBleBridgeCoreTests();
  RunTacxFecTests();
  RunUiModelTests();
  RunGattMirrorTests();
  RunWifiConfigTests();
  return UNITY_END();
}
