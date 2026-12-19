#include <unity.h>

#include "bridge_core/ui_model.h"

namespace {

using namespace bikebridge::core;

void test_screen_circular_navigation() {
  TEST_ASSERT_EQUAL_INT(ScreenId::kStatus, NextScreen(ScreenId::kDashboard));
  TEST_ASSERT_EQUAL_INT(ScreenId::kTrainerPicker, NextScreen(ScreenId::kStatus));
  TEST_ASSERT_EQUAL_INT(ScreenId::kHrPicker, NextScreen(ScreenId::kTrainerPicker));
  TEST_ASSERT_EQUAL_INT(ScreenId::kDashboard, NextScreen(ScreenId::kHrPicker));

  TEST_ASSERT_EQUAL_INT(ScreenId::kHrPicker, PrevScreen(ScreenId::kDashboard));
  TEST_ASSERT_EQUAL_INT(ScreenId::kTrainerPicker, PrevScreen(ScreenId::kHrPicker));
  TEST_ASSERT_EQUAL_INT(ScreenId::kStatus, PrevScreen(ScreenId::kTrainerPicker));
  TEST_ASSERT_EQUAL_INT(ScreenId::kDashboard, PrevScreen(ScreenId::kStatus));
}

void test_power_zones_and_500w_gauge_arc() {
  TEST_ASSERT_EQUAL_INT(PowerZone::kRecovery, ClassifyPowerZone(0));
  TEST_ASSERT_EQUAL_INT(PowerZone::kRecovery, ClassifyPowerZone(99));
  TEST_ASSERT_EQUAL_INT(PowerZone::kEndurance, ClassifyPowerZone(100));
  TEST_ASSERT_EQUAL_INT(PowerZone::kTempo, ClassifyPowerZone(200));
  TEST_ASSERT_EQUAL_INT(PowerZone::kThreshold, ClassifyPowerZone(250));
  TEST_ASSERT_EQUAL_INT(PowerZone::kVo2Max, ClassifyPowerZone(350));

  TEST_ASSERT_EQUAL_UINT8(0, PowerArcPercent(-10));
  TEST_ASSERT_EQUAL_UINT8(0, PowerArcPercent(0));
  TEST_ASSERT_EQUAL_UINT8(50, PowerArcPercent(250));   // 250 / 500 = 50%
  TEST_ASSERT_EQUAL_UINT8(100, PowerArcPercent(500));  // 500 / 500 = 100%
  TEST_ASSERT_EQUAL_UINT8(100, PowerArcPercent(950));  // Clamped at 100%
}

void test_ble_device_list_dedupe_rssi_sort_and_capacity() {
  BleDeviceList list;
  list.Upsert("E1:0D:16:F0:8D:EB", "Amazfit Helio Strap", -86);
  list.Upsert("C1:EE:84:72:4E:9D", "TRACKR HR D025", -66);
  list.Upsert("42:D1:7D:5D:15:B3", "Google Fitbit Air", -71);

  TEST_ASSERT_EQUAL_UINT32(3, list.Count());
  // Strongest RSSI first: TRACKR (-66), Fitbit (-71), Amazfit (-86)
  TEST_ASSERT_EQUAL_STRING("TRACKR HR D025", list.At(0).name);
  TEST_ASSERT_EQUAL_STRING("Google Fitbit Air", list.At(1).name);
  TEST_ASSERT_EQUAL_STRING("Amazfit Helio Strap", list.At(2).name);

  // Case-insensitive update moves Amazfit to top if RSSI strengthens
  list.Upsert("e1:0d:16:f0:8d:eb", "", -55);
  TEST_ASSERT_EQUAL_UINT32(3, list.Count());
  TEST_ASSERT_EQUAL_STRING("Amazfit Helio Strap", list.At(0).name);
  TEST_ASSERT_EQUAL_INT8(-55, list.At(0).rssi);

  // Fill past capacity (6): stronger device evicts weakest, weaker is ignored
  list.Upsert("00:00:00:00:00:01", "Dev1", -75);
  list.Upsert("00:00:00:00:00:02", "Dev2", -80);
  list.Upsert("00:00:00:00:00:03", "Dev3", -90);
  TEST_ASSERT_EQUAL_UINT32(6, list.Count());
  TEST_ASSERT_EQUAL_STRING("Dev3", list.At(5).name);

  list.Upsert("00:00:00:00:00:04", "TooWeak", -95);
  TEST_ASSERT_NULL(list.FindByMac("00:00:00:00:00:04"));

  list.Upsert("00:00:00:00:00:05", "StrongNew", -60);
  TEST_ASSERT_NOT_NULL(list.FindByMac("00:00:00:00:00:05"));
  TEST_ASSERT_NULL(list.FindByMac("00:00:00:00:00:03"));
}

void test_display_sleep_policy_120s_and_wake_guard() {
  DisplaySleepPolicy policy(120000, 400);
  policy.Init(1000);
  TEST_ASSERT_TRUE(policy.IsAwake());

  // Stays awake during active ride even past 120 s
  TEST_ASSERT_TRUE(policy.Evaluate(200000, true));
  TEST_ASSERT_TRUE(policy.IsAwake());

  // Goes to sleep 120 s after ride stops
  TEST_ASSERT_TRUE(policy.Evaluate(319999, false));
  TEST_ASSERT_FALSE(policy.Evaluate(320000, false));
  TEST_ASSERT_FALSE(policy.IsAwake());

  // Touch wakes display and activates 400 ms wake-tap suppression guard
  TEST_ASSERT_TRUE(policy.OnTouch(325000));
  TEST_ASSERT_TRUE(policy.IsAwake());
  TEST_ASSERT_TRUE(policy.ShouldSuppressTouchAction(325200));
  TEST_ASSERT_FALSE(policy.ShouldSuppressTouchAction(325400));

  // Second touch while awake does not report a wake event
  TEST_ASSERT_FALSE(policy.OnTouch(326000));
}

void test_splash_policy_timeout_tap_and_rollover() {
  SplashPolicy splash(2000);
  TEST_ASSERT_FALSE(splash.IsActive());
  TEST_ASSERT_FALSE(splash.PollShouldDismiss(5000));

  // Normal 2000 ms timeout.
  splash.Start(1000);
  TEST_ASSERT_TRUE(splash.IsActive());
  TEST_ASSERT_FALSE(splash.PollShouldDismiss(2999));
  TEST_ASSERT_TRUE(splash.PollShouldDismiss(3000));
  TEST_ASSERT_FALSE(splash.IsActive());
  // One-shot idempotence.
  TEST_ASSERT_FALSE(splash.PollShouldDismiss(3500));

  // Early tap-to-dismiss.
  splash.Start(5000);
  splash.RequestDismiss();
  TEST_ASSERT_TRUE(splash.PollShouldDismiss(5100));
  TEST_ASSERT_FALSE(splash.IsActive());

  // uint32_t millisecond wraparound safety.
  splash.Start(0xFFFFFF00U);
  TEST_ASSERT_FALSE(splash.PollShouldDismiss(0xFFFFFFFEU));
  TEST_ASSERT_FALSE(splash.PollShouldDismiss(0x00000600U));  // +1792 ms
  TEST_ASSERT_TRUE(splash.PollShouldDismiss(0x00000700U));   // +2048 ms
  TEST_ASSERT_FALSE(splash.IsActive());
}

}  // namespace

void RunUiModelTests() {
  RUN_TEST(test_screen_circular_navigation);
  RUN_TEST(test_power_zones_and_500w_gauge_arc);
  RUN_TEST(test_ble_device_list_dedupe_rssi_sort_and_capacity);
  RUN_TEST(test_display_sleep_policy_120s_and_wake_guard);
  RUN_TEST(test_splash_policy_timeout_tap_and_rollover);
}
