#include <unity.h>

#include <cstring>

#include "bridge_core/wifi_config.h"

namespace {

using namespace bikebridge::core;

void test_wifi_credentials_validation() {
  // Valid WPA2 and open networks.
  TEST_ASSERT_TRUE(ValidateWifiCredentials("MyHomeWiFi", "supersecret"));
  TEST_ASSERT_TRUE(ValidateWifiCredentials("CafeFree", ""));
  TEST_ASSERT_TRUE(ValidateWifiCredentials("CafeFree", nullptr));
  TEST_ASSERT_TRUE(ValidateWifiCredentials("12345678901234567890123456789012", "12345678"));

  // Invalid SSIDs.
  TEST_ASSERT_FALSE(ValidateWifiCredentials(nullptr, "12345678"));
  TEST_ASSERT_FALSE(ValidateWifiCredentials("", "12345678"));
  TEST_ASSERT_FALSE(ValidateWifiCredentials("123456789012345678901234567890123", "12345678"));
  TEST_ASSERT_FALSE(ValidateWifiCredentials("Bad\nSSID", "12345678"));

  // Invalid passwords (1..7 chars or >63 chars or control char).
  TEST_ASSERT_FALSE(ValidateWifiCredentials("MyHomeWiFi", "short7!"));
  char too_long_pass[65];
  std::memset(too_long_pass, 'a', 64);
  too_long_pass[64] = '\0';
  TEST_ASSERT_FALSE(ValidateWifiCredentials("MyHomeWiFi", too_long_pass));
  TEST_ASSERT_FALSE(ValidateWifiCredentials("MyHomeWiFi", "pass\tword"));
}

void test_url_decode_and_html_escape() {
  char out[64] = "";
  TEST_ASSERT_TRUE(UrlDecodeFormValue("My+Home%20WiFi%21%26%2B", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("My Home WiFi!&+", out);

  // Reject malformed escapes and buffer overflow.
  TEST_ASSERT_FALSE(UrlDecodeFormValue("Bad%2", out, sizeof(out)));
  TEST_ASSERT_FALSE(UrlDecodeFormValue("Bad%ZZ", out, sizeof(out)));
  char tiny[4] = "";
  TEST_ASSERT_FALSE(UrlDecodeFormValue("Hello", tiny, sizeof(tiny)));

  // HTML escaping prevents broken markup / XSS in scanned SSIDs.
  char esc[64] = "";
  const std::size_t n = HtmlEscape("<Bob's & \"Wi-Fi\">", esc, sizeof(esc));
  TEST_ASSERT_EQUAL_STRING("&lt;Bob&#39;s &amp; &quot;Wi-Fi&quot;&gt;", esc);
  TEST_ASSERT_EQUAL_UINT32(std::strlen(esc), n);

  // Truncation never splits an HTML entity.
  char short_esc[6] = "";
  HtmlEscape("ab<c", short_esc, sizeof(short_esc));
  TEST_ASSERT_EQUAL_STRING("ab", short_esc);
}

void test_wifi_provisioning_policy_transitions() {
  WifiProvisioningPolicy policy(20000, 180000);

  // 1. Empty NVS -> immediately enters portal.
  policy.Init(1000, false);
  TEST_ASSERT_EQUAL_INT(WifiProvisioningPolicy::Mode::kPortalActive, policy.CurrentMode());
  TEST_ASSERT_FALSE(policy.ExitPortal(2000));  // Cannot exit without saved credentials.

  // 2. Saved credentials -> connects, falls back to portal after 20 s if offline.
  policy.Init(1000, true);
  TEST_ASSERT_EQUAL_INT(WifiProvisioningPolicy::Mode::kBootConnecting, policy.CurrentMode());
  TEST_ASSERT_EQUAL_INT(WifiProvisioningPolicy::Mode::kBootConnecting,
                        policy.Evaluate(20999, false));
  TEST_ASSERT_EQUAL_INT(WifiProvisioningPolicy::Mode::kPortalActive, policy.Evaluate(21000, false));

  // 3. Auto-retries STA after 180 s in boot-fallback portal (e.g., router reboot recovery).
  TEST_ASSERT_EQUAL_INT(WifiProvisioningPolicy::Mode::kPortalActive,
                        policy.Evaluate(200999, false));
  TEST_ASSERT_EQUAL_INT(WifiProvisioningPolicy::Mode::kBootConnecting,
                        policy.Evaluate(201000, false));

  // 4. Once connected, transient Wi-Fi drop NEVER hijacks into portal mid-ride.
  TEST_ASSERT_EQUAL_INT(WifiProvisioningPolicy::Mode::kConnected, policy.Evaluate(202000, true));
  TEST_ASSERT_EQUAL_INT(WifiProvisioningPolicy::Mode::kBootConnecting,
                        policy.Evaluate(205000, false));
  TEST_ASSERT_EQUAL_INT(WifiProvisioningPolicy::Mode::kBootConnecting,
                        policy.Evaluate(300000, false));

  // 5. Manual portal trigger blocked while Zwift is connected, allowed when idle.
  TEST_ASSERT_FALSE(policy.RequestPortal(301000, true));
  TEST_ASSERT_TRUE(policy.RequestPortal(302000, false));
  TEST_ASSERT_TRUE(policy.IsPortalActive());
  // Manual portal does not auto-exit on 180 s timer.
  TEST_ASSERT_EQUAL_INT(WifiProvisioningPolicy::Mode::kPortalActive,
                        policy.Evaluate(600000, false));
  // Explicit ExitPortal returns to STA connecting.
  TEST_ASSERT_TRUE(policy.ExitPortal(601000));
  TEST_ASSERT_EQUAL_INT(WifiProvisioningPolicy::Mode::kBootConnecting, policy.CurrentMode());
}

}  // namespace

void RunWifiConfigTests() {
  RUN_TEST(test_wifi_credentials_validation);
  RUN_TEST(test_url_decode_and_html_escape);
  RUN_TEST(test_wifi_provisioning_policy_transitions);
}
