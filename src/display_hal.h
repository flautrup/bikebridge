#pragma once

#include <cstdint>

namespace bikebridge::display {

// Initializes GC9A01 (LovyanGFX over SPI2 DMA), CST816S touch (I2C), and LVGL.
bool Init();

// Advances LVGL tick using elapsed millis() and runs lv_timer_handler().
void Tick();

// Wakes the display panel and turns the backlight on.
void Wake();

// Puts the display panel into low-power sleep and turns the backlight off.
void Sleep();

// Returns true when the display is currently awake.
bool IsAwake();

// Returns the millis() timestamp of the most recent touch event.
uint32_t LastTouchMs();

// Consumes a hardware-detected CST816S horizontal swipe: +1 (left -> next), -1 (right -> prev),
// or 0 if none.
int8_t ConsumeSwipeGesture();

}  // namespace bikebridge::display
