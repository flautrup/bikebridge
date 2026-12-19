#include "display_hal.h"

#include <Arduino.h>
#include <CST816S.h>
#include <lvgl.h>

#define LGFX_USE_V1
#include <LovyanGFX.hpp>

#include "board_esp32_2424s012c.h"

namespace bikebridge::display {
namespace {

using namespace bikebridge::board;

class LgfxGc9a01 : public lgfx::LGFX_Device {
 public:
  LgfxGc9a01() {
    {
      auto cfg = bus_instance_.config();
      cfg.spi_host = SPI2_HOST;
      cfg.spi_mode = 0;
      cfg.freq_write = kLcdSpiFreqWriteHz;
      cfg.freq_read = kLcdSpiFreqReadHz;
      cfg.spi_3wire = true;
      cfg.use_lock = true;
      cfg.dma_channel = SPI_DMA_CH_AUTO;
      cfg.pin_sclk = kLcdSclkPin;
      cfg.pin_mosi = kLcdMosiPin;
      cfg.pin_miso = kLcdMisoPin;
      cfg.pin_dc = kLcdDcPin;
      bus_instance_.config(cfg);
      panel_instance_.setBus(&bus_instance_);
    }
    {
      auto cfg = panel_instance_.config();
      cfg.pin_cs = kLcdCsPin;
      cfg.pin_rst = kLcdRstPin;
      cfg.pin_busy = -1;
      cfg.memory_width = kDisplayWidth;
      cfg.memory_height = kDisplayHeight;
      cfg.panel_width = kDisplayWidth;
      cfg.panel_height = kDisplayHeight;
      cfg.offset_x = 0;
      cfg.offset_y = 0;
      cfg.offset_rotation = 0;
      cfg.dummy_read_pixel = 8;
      cfg.dummy_read_bits = 1;
      cfg.readable = false;
      cfg.invert = true;
      cfg.rgb_order = false;
      cfg.dlen_16bit = false;
      cfg.bus_shared = false;
      panel_instance_.config(cfg);
    }
    setPanel(&panel_instance_);
  }

 private:
  lgfx::Panel_GC9A01 panel_instance_;
  lgfx::Bus_SPI bus_instance_;
};

constexpr uint32_t kDrawBufLines = 20;
constexpr uint32_t kDrawBufPixels = static_cast<uint32_t>(kDisplayWidth) * kDrawBufLines;

LgfxGc9a01 g_tft;
CST816S g_touch(kTouchSdaPin, kTouchSclPin, kTouchRstPin, kTouchIntPin);

lv_color_t g_lv_buf1[kDrawBufPixels];
lv_color_t g_lv_buf2[kDrawBufPixels];
lv_disp_draw_buf_t g_lv_disp_buf;
lv_disp_drv_t g_lv_disp_drv;
lv_indev_drv_t g_lv_indev_drv;

bool g_display_awake = true;
uint32_t g_last_touch_ms = 0;
uint32_t g_last_tick_ms = 0;
bool g_touch_pressed = false;
lv_coord_t g_touch_x = 0;
lv_coord_t g_touch_y = 0;
uint32_t g_touch_press_ms = 0;
int8_t g_pending_hw_swipe = 0;
uint32_t g_last_swipe_ms = 0;

constexpr uint32_t kTouchAutoReleaseMs = 120;
constexpr uint32_t kSwipeDebounceMs = 300;

void LvFlushCb(lv_disp_drv_t* drv, const lv_area_t* area, lv_color_t* px_map) {
  if (!g_display_awake) {
    lv_disp_flush_ready(drv);
    return;
  }
  if (g_tft.getStartCount() == 0) {
    g_tft.startWrite();
  }
  const int32_t width = area->x2 - area->x1 + 1;
  const int32_t height = area->y2 - area->y1 + 1;
  g_tft.pushImageDMA(area->x1, area->y1, width, height,
                     reinterpret_cast<uint16_t*>(&px_map->full));
  lv_disp_flush_ready(drv);
}

void LvTouchCb(lv_indev_drv_t* drv, lv_indev_data_t* data) {
  (void)drv;
  const uint32_t now = millis();
  if (g_touch.available()) {
    g_last_touch_ms = now;
    const uint8_t gesture = g_touch.data.gestureID;
    if ((gesture == SWIPE_LEFT || gesture == SWIPE_RIGHT) &&
        (now - g_last_swipe_ms >= kSwipeDebounceMs)) {
      g_pending_hw_swipe = (gesture == SWIPE_LEFT) ? 1 : -1;
      g_last_swipe_ms = now;
      g_touch_pressed = false;
    } else if (g_touch.data.points > 0 && g_touch.data.event != 1) {
      g_touch_x = static_cast<lv_coord_t>(g_touch.data.x);
      g_touch_y = static_cast<lv_coord_t>(g_touch.data.y);
      g_touch_pressed = true;
      g_touch_press_ms = now;
    } else {
      g_touch_pressed = false;
    }
  } else if (g_touch_pressed && (now - g_touch_press_ms >= kTouchAutoReleaseMs)) {
    g_touch_pressed = false;
  }

  data->point.x = g_touch_x;
  data->point.y = g_touch_y;
  data->state = g_touch_pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

}  // namespace

bool Init() {
  if (kLcdBacklightPin >= 0) {
    pinMode(kLcdBacklightPin, OUTPUT);
    digitalWrite(kLcdBacklightPin, HIGH);
  }

  g_tft.init();
  g_tft.initDMA();
  g_tft.startWrite();
  g_tft.setRotation(0);
  g_tft.setBrightness(255);
  g_tft.fillScreen(TFT_BLACK);

  g_touch.begin();

  lv_init();
  lv_disp_draw_buf_init(&g_lv_disp_buf, g_lv_buf1, g_lv_buf2, kDrawBufPixels);

  lv_disp_drv_init(&g_lv_disp_drv);
  g_lv_disp_drv.hor_res = kDisplayWidth;
  g_lv_disp_drv.ver_res = kDisplayHeight;
  g_lv_disp_drv.flush_cb = LvFlushCb;
  g_lv_disp_drv.draw_buf = &g_lv_disp_buf;
  lv_disp_drv_register(&g_lv_disp_drv);

  lv_indev_drv_init(&g_lv_indev_drv);
  g_lv_indev_drv.type = LV_INDEV_TYPE_POINTER;
  g_lv_indev_drv.read_cb = LvTouchCb;
  lv_indev_drv_register(&g_lv_indev_drv);

  g_display_awake = true;
  g_last_tick_ms = millis();
  Serial.println("[display] LVGL + GC9A01 + CST816S ready");
  return true;
}

void Tick() {
  const uint32_t now = millis();
  const uint32_t elapsed = now - g_last_tick_ms;
  if (elapsed > 0) {
    lv_tick_inc(elapsed);
    g_last_tick_ms = now;
  }
  lv_timer_handler();
}

void Wake() {
  if (!g_display_awake) {
    g_tft.wakeup();
    g_tft.setBrightness(255);
    if (kLcdBacklightPin >= 0) {
      digitalWrite(kLcdBacklightPin, HIGH);
    }
    if (g_tft.getStartCount() == 0) {
      g_tft.startWrite();
    }
    g_display_awake = true;
    lv_obj_t* act = lv_scr_act();
    if (act != nullptr) {
      lv_obj_invalidate(act);
    }
    Serial.println("[display] Woke up");
  }
}

void Sleep() {
  if (g_display_awake) {
    g_display_awake = false;
    g_tft.waitDMA();
    if (g_tft.getStartCount() > 0) {
      g_tft.endWrite();
    }
    if (kLcdBacklightPin >= 0) {
      digitalWrite(kLcdBacklightPin, LOW);
    }
    g_tft.setBrightness(0);
    g_tft.sleep();
    Serial.println("[display] Sleeping");
  }
}

bool IsAwake() { return g_display_awake; }

uint32_t LastTouchMs() { return g_last_touch_ms; }

int8_t ConsumeSwipeGesture() {
  const int8_t dir = g_pending_hw_swipe;
  g_pending_hw_swipe = 0;
  return dir;
}

}  // namespace bikebridge::display
