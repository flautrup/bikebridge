#include <Arduino.h>
#include <lvgl.h>

#include <cstdio>

#include "board_esp32_2424s012c.h"
#include "bridge_core/bridge_state.h"
#include "dircon/protocol.h"
#include "display_hal.h"

namespace {

constexpr uint32_t kSerialBaudRate = 115200;
constexpr uint32_t kLoopDelayMs = 5;

lv_obj_t* g_touch_label = nullptr;
uint32_t g_tap_count = 0;

void OnScreenClicked(lv_event_t* event) {
  (void)event;
  ++g_tap_count;
  if (g_touch_label != nullptr) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "Touch OK (%lu)", static_cast<unsigned long>(g_tap_count));
    lv_label_set_text(g_touch_label, buf);
  }
  Serial.printf("[ui] Screen tapped (%lu)\n", static_cast<unsigned long>(g_tap_count));
}

void BuildBootScreen() {
  lv_obj_t* scr = lv_scr_act();
  lv_obj_set_style_bg_color(scr, lv_color_hex(0x0D0D0D), 0);
  lv_obj_set_style_bg_opa(scr, LV_OPA_100, 0);
  lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(scr, OnScreenClicked, LV_EVENT_CLICKED, nullptr);

  lv_obj_t* title = lv_label_create(scr);
  lv_label_set_text(title, "BikeBridge");
  lv_obj_set_style_text_color(title, lv_color_hex(0x4FC3F7), 0);
  lv_obj_set_style_text_font(title, &lv_font_montserrat_24, 0);
  lv_obj_align(title, LV_ALIGN_CENTER, 0, -34);

  lv_obj_t* status = lv_label_create(scr);
  char status_buf[48];
  std::snprintf(status_buf, sizeof(status_buf), "State: %s\nDIRCON :%u",
                bikebridge::core::BridgeStateName(bikebridge::core::BridgeState::kIdle),
                bikebridge::dircon::kDefaultTcpPort);
  lv_label_set_text(status, status_buf);
  lv_obj_set_style_text_align(status, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_text_color(status, lv_color_hex(0xFFFFFF), 0);
  lv_obj_set_style_text_font(status, &lv_font_montserrat_14, 0);
  lv_obj_align(status, LV_ALIGN_CENTER, 0, 8);

  g_touch_label = lv_label_create(scr);
  lv_label_set_text(g_touch_label, "Tap screen to test");
  lv_obj_set_style_text_align(g_touch_label, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_text_color(g_touch_label, lv_color_hex(0x66BB6A), 0);
  lv_obj_set_style_text_font(g_touch_label, &lv_font_montserrat_14, 0);
  lv_obj_align(g_touch_label, LV_ALIGN_CENTER, 0, 52);
}

}  // namespace

void setup() {
  Serial.begin(kSerialBaudRate);
  delay(500);

  Serial.println();
  Serial.println("=== BikeBridge Firmware ===");
  Serial.printf("Board: %s (GC9A01 %dx%d + CST816S)\n",
                bikebridge::board::kBoardName,
                bikebridge::board::kDisplayWidth,
                bikebridge::board::kDisplayHeight);
  Serial.printf("DIRCON target: %s.%s port %u\n",
                bikebridge::dircon::kMdnsServiceType,
                bikebridge::dircon::kMdnsProtocol,
                bikebridge::dircon::kDefaultTcpPort);
  Serial.printf("Initial state: %s\n",
                bikebridge::core::BridgeStateName(bikebridge::core::BridgeState::kIdle));

  bikebridge::display::Init();
  BuildBootScreen();
  bikebridge::display::Tick();
}

void loop() {
  bikebridge::display::Tick();
  delay(kLoopDelayMs);
}
