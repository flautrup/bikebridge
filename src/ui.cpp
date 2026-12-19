#include "ui.h"

#include <lvgl.h>

#include <array>
#include <cstdio>
#include <cstring>

#include "assets/splash_logo.h"

namespace bikebridge::ui {
namespace {

constexpr std::size_t kScreenCount = static_cast<std::size_t>(core::ScreenId::kCount);
constexpr std::size_t kPickerVisibleRows = 4;
constexpr uint32_t kScreenAnimMs = 200;
constexpr uint32_t kSplashFadeMs = 250;

// Dark high-contrast cycling HUD palette.
constexpr uint32_t kHexBg = 0x0D0D0D;
constexpr uint32_t kHexArcTrack = 0x20262C;
constexpr uint32_t kHexRowBg = 0x1B1F24;
constexpr uint32_t kHexRowBorder = 0x2E3640;
constexpr uint32_t kHexRowConnectedBg = 0x143322;
constexpr uint32_t kHexRowConnectedBorder = 0x66BB6A;
constexpr uint32_t kHexRowLockedBg = 0x132B3A;
constexpr uint32_t kHexRowLockedBorder = 0x4FC3F7;
constexpr uint32_t kHexBtnScanBg = 0x1565C0;
constexpr uint32_t kHexBtnAutoBg = 0x37474F;
constexpr uint32_t kHexBtnAutoActiveBg = 0x2E7D32;
constexpr uint32_t kHexTextWhite = 0xFFFFFF;
constexpr uint32_t kHexTextMuted = 0x90A4AE;
constexpr uint32_t kHexTextDim = 0x607D8B;
constexpr uint32_t kHexGreen = 0x66BB6A;
constexpr uint32_t kHexCyan = 0x4FC3F7;
constexpr uint32_t kHexAmber = 0xFFD54F;
constexpr uint32_t kHexRed = 0xEF5350;
constexpr uint32_t kHexDotInactive = 0x455A64;

lv_color_t PowerZoneColor(core::PowerZone zone) {
  switch (zone) {
    case core::PowerZone::kRecovery:
      return lv_color_hex(0x78909C);
    case core::PowerZone::kEndurance:
      return lv_color_hex(0x29B6F6);
    case core::PowerZone::kTempo:
      return lv_color_hex(0x66BB6A);
    case core::PowerZone::kThreshold:
      return lv_color_hex(0xFFB300);
    case core::PowerZone::kVo2Max:
    default:
      return lv_color_hex(0xEF5350);
  }
}

void CopyCString(char* dst, std::size_t cap, const char* src) {
  if (cap == 0) {
    return;
  }
  if (src == nullptr) {
    dst[0] = '\0';
    return;
  }
  std::size_t i = 0;
  while (i + 1 < cap && src[i] != '\0') {
    dst[i] = src[i];
    ++i;
  }
  dst[i] = '\0';
}

struct PickerRowWidgets {
  lv_obj_t* btn = nullptr;
  lv_obj_t* lbl_name = nullptr;
  lv_obj_t* lbl_rssi = nullptr;
};

struct PickerScreenWidgets {
  lv_obj_t* screen = nullptr;
  lv_obj_t* lbl_sub = nullptr;
  lv_obj_t* lbl_empty = nullptr;
  std::array<PickerRowWidgets, kPickerVisibleRows> rows{};
  std::array<core::BleDeviceInfo, kPickerVisibleRows> row_data{};
  std::size_t visible_count = 0;
  lv_obj_t* btn_scan = nullptr;
  lv_obj_t* lbl_scan = nullptr;
  lv_obj_t* btn_auto = nullptr;
  lv_obj_t* lbl_auto = nullptr;
};

// Shared styles.
bool g_styles_initialized = false;
lv_style_t g_style_scr;
lv_style_t g_style_row;
lv_style_t g_style_pill_btn;

// Screen registry & navigation state.
std::array<lv_obj_t*, kScreenCount> g_screens{};
lv_obj_t* g_scr_splash = nullptr;
bool g_splash_active = false;
bool g_splash_dismiss_requested = false;
core::ScreenId g_current_screen = core::ScreenId::kDashboard;
bool g_suppress_input = false;
uint32_t g_last_nav_ms = 0;
UiAction g_pending_action{};

// Screen 0: Dashboard widgets.
lv_obj_t* g_arc_power = nullptr;
lv_obj_t* g_dot_trainer = nullptr;
lv_obj_t* g_dot_hr = nullptr;
lv_obj_t* g_dot_wifi = nullptr;
lv_obj_t* g_lbl_watts = nullptr;
lv_obj_t* g_lbl_cadence = nullptr;
lv_obj_t* g_lbl_hr = nullptr;

// Screen 1: Status widgets.
lv_obj_t* g_lbl_state_badge = nullptr;
lv_obj_t* g_lbl_status_trainer = nullptr;
lv_obj_t* g_lbl_status_hr = nullptr;
lv_obj_t* g_lbl_status_ip = nullptr;
lv_obj_t* g_lbl_status_zwift = nullptr;
lv_obj_t* g_btn_status_mode = nullptr;
lv_obj_t* g_lbl_status_mode = nullptr;
lv_obj_t* g_btn_status_wifi = nullptr;
lv_obj_t* g_lbl_status_wifi = nullptr;

// Screens 2 & 3: Picker widgets.
PickerScreenWidgets g_trainer_picker{};
PickerScreenWidgets g_hr_picker{};

void EnqueueAction(ActionType type, const char* mac = nullptr, const char* name = nullptr) {
  g_pending_action.type = type;
  CopyCString(g_pending_action.mac, sizeof(g_pending_action.mac), mac);
  CopyCString(g_pending_action.name, sizeof(g_pending_action.name), name);
}

void SwitchScreen(core::ScreenId target, lv_scr_load_anim_t anim) {
  const std::size_t idx = static_cast<std::size_t>(target);
  if (idx >= kScreenCount || g_screens[idx] == nullptr || target == g_current_screen) {
    return;
  }
  const uint32_t now = lv_tick_get();
  if (now - g_last_nav_ms < 250) {
    return;
  }
  g_last_nav_ms = now;
  g_current_screen = target;
  lv_scr_load_anim(g_screens[idx], anim, kScreenAnimMs, 0, false);
}

void OnScreenGesture(lv_event_t* event) {
  if (g_suppress_input || lv_event_get_code(event) != LV_EVENT_GESTURE) {
    return;
  }
  const lv_dir_t dir = lv_indev_get_gesture_dir(lv_indev_get_act());
  if (dir == LV_DIR_LEFT) {
    lv_indev_wait_release(lv_indev_get_act());
    SwitchScreen(core::NextScreen(g_current_screen), LV_SCR_LOAD_ANIM_MOVE_LEFT);
  } else if (dir == LV_DIR_RIGHT) {
    lv_indev_wait_release(lv_indev_get_act());
    SwitchScreen(core::PrevScreen(g_current_screen), LV_SCR_LOAD_ANIM_MOVE_RIGHT);
  }
}

void OnPageDotsClicked(lv_event_t* event) {
  (void)event;
  if (g_suppress_input) {
    return;
  }
  SwitchScreen(core::NextScreen(g_current_screen), LV_SCR_LOAD_ANIM_MOVE_LEFT);
}

void OnStatusDiagClicked(lv_event_t* event) {
  (void)event;
  if (g_suppress_input) {
    return;
  }
  EnqueueAction(ActionType::kDumpDiag);
}

void OnToggleModeClicked(lv_event_t* event) {
  (void)event;
  if (g_suppress_input) {
    return;
  }
  EnqueueAction(ActionType::kToggleBridgeMode);
}

void OnToggleWifiPortalClicked(lv_event_t* event) {
  (void)event;
  if (g_suppress_input) {
    return;
  }
  EnqueueAction(ActionType::kToggleWifiPortal);
}

void OnTrainerRowClicked(lv_event_t* event) {
  if (g_suppress_input) {
    return;
  }
  const std::size_t row_idx = reinterpret_cast<uintptr_t>(lv_event_get_user_data(event));
  if (row_idx < g_trainer_picker.visible_count) {
    const auto& dev = g_trainer_picker.row_data[row_idx];
    EnqueueAction(ActionType::kSelectTrainer, dev.mac, dev.name);
  }
}

void OnHrRowClicked(lv_event_t* event) {
  if (g_suppress_input) {
    return;
  }
  const std::size_t row_idx = reinterpret_cast<uintptr_t>(lv_event_get_user_data(event));
  if (row_idx < g_hr_picker.visible_count) {
    const auto& dev = g_hr_picker.row_data[row_idx];
    EnqueueAction(ActionType::kSelectHr, dev.mac, dev.name);
  }
}

void OnRescanClicked(lv_event_t* event) {
  (void)event;
  if (g_suppress_input) {
    return;
  }
  EnqueueAction(ActionType::kRescan);
}

void OnAutoTrainerClicked(lv_event_t* event) {
  (void)event;
  if (g_suppress_input) {
    return;
  }
  EnqueueAction(ActionType::kAutoTrainer);
}

void OnAutoHrClicked(lv_event_t* event) {
  (void)event;
  if (g_suppress_input) {
    return;
  }
  EnqueueAction(ActionType::kAutoHr);
}

void OnSplashClicked(lv_event_t* event) {
  (void)event;
  if (g_splash_active) {
    g_splash_dismiss_requested = true;
  }
}

void InitStyles() {
  if (g_styles_initialized) {
    return;
  }
  g_styles_initialized = true;
  lv_style_init(&g_style_scr);
  lv_style_set_bg_color(&g_style_scr, lv_color_hex(kHexBg));
  lv_style_set_bg_opa(&g_style_scr, LV_OPA_100);
  lv_style_set_border_width(&g_style_scr, 0);
  lv_style_set_pad_all(&g_style_scr, 0);

  lv_style_init(&g_style_row);
  lv_style_set_radius(&g_style_row, 8);
  lv_style_set_bg_color(&g_style_row, lv_color_hex(kHexRowBg));
  lv_style_set_bg_opa(&g_style_row, LV_OPA_100);
  lv_style_set_border_width(&g_style_row, 1);
  lv_style_set_border_color(&g_style_row, lv_color_hex(kHexRowBorder));
  lv_style_set_pad_left(&g_style_row, 8);
  lv_style_set_pad_right(&g_style_row, 8);
  lv_style_set_pad_top(&g_style_row, 0);
  lv_style_set_pad_bottom(&g_style_row, 0);
  lv_style_set_shadow_width(&g_style_row, 0);

  lv_style_init(&g_style_pill_btn);
  lv_style_set_radius(&g_style_pill_btn, 13);
  lv_style_set_bg_opa(&g_style_pill_btn, LV_OPA_100);
  lv_style_set_border_width(&g_style_pill_btn, 0);
  lv_style_set_shadow_width(&g_style_pill_btn, 0);
  lv_style_set_pad_all(&g_style_pill_btn, 0);
}

lv_obj_t* CreateBaseScreen(core::ScreenId id) {
  lv_obj_t* scr = lv_obj_create(nullptr);
  lv_obj_add_style(scr, &g_style_scr, 0);
  lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_event_cb(scr, OnScreenGesture, LV_EVENT_GESTURE, nullptr);

  // Tappable bottom page-indicator bar (4 dots) as sweaty-finger navigation fallback.
  lv_obj_t* bar = lv_obj_create(scr);
  lv_obj_set_size(bar, 120, 32);
  lv_obj_align(bar, LV_ALIGN_BOTTOM_MID, 0, -2);
  lv_obj_set_style_bg_opa(bar, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(bar, 0, 0);
  lv_obj_set_style_pad_all(bar, 0, 0);
  lv_obj_clear_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(bar, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(bar, OnPageDotsClicked, LV_EVENT_CLICKED, nullptr);

  const std::size_t active_idx = static_cast<std::size_t>(id);
  for (std::size_t i = 0; i < kScreenCount; ++i) {
    lv_obj_t* dot = lv_obj_create(bar);
    const bool is_active = (i == active_idx);
    const lv_coord_t sz = is_active ? 8 : 6;
    lv_obj_set_size(dot, sz, sz);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(dot, lv_color_hex(is_active ? kHexCyan : kHexDotInactive), 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_100, 0);
    lv_obj_set_style_border_width(dot, 0, 0);
    lv_obj_clear_flag(dot, LV_OBJ_FLAG_CLICKABLE);
    const lv_coord_t x_off = static_cast<lv_coord_t>((static_cast<int>(i) * 16) - 24);
    lv_obj_align(dot, LV_ALIGN_CENTER, x_off, 2);
  }

  g_screens[active_idx] = scr;
  return scr;
}

lv_obj_t* CreateStatusDotChip(lv_obj_t* parent, lv_coord_t x_off, lv_coord_t y_off,
                              const char* letter) {
  lv_obj_t* dot = lv_obj_create(parent);
  lv_obj_set_size(dot, 10, 10);
  lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(dot, lv_color_hex(kHexDotInactive), 0);
  lv_obj_set_style_bg_opa(dot, LV_OPA_100, 0);
  lv_obj_set_style_border_width(dot, 0, 0);
  lv_obj_clear_flag(dot, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_align(dot, LV_ALIGN_CENTER, x_off - 8, y_off);

  lv_obj_t* lbl = lv_label_create(parent);
  lv_label_set_text(lbl, letter);
  lv_obj_set_style_text_font(lbl, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(lbl, lv_color_hex(kHexTextMuted), 0);
  lv_obj_align(lbl, LV_ALIGN_CENTER, x_off + 6, y_off);

  return dot;
}

void BuildDashboardScreen() {
  lv_obj_t* scr = CreateBaseScreen(core::ScreenId::kDashboard);

  // 270-degree outer radial power arc (0-500 W).
  g_arc_power = lv_arc_create(scr);
  lv_obj_set_size(g_arc_power, 224, 224);
  lv_obj_center(g_arc_power);
  lv_arc_set_rotation(g_arc_power, 135);
  lv_arc_set_bg_angles(g_arc_power, 0, 270);
  lv_arc_set_range(g_arc_power, 0, 100);
  lv_arc_set_value(g_arc_power, 0);
  lv_obj_clear_flag(g_arc_power, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_arc_width(g_arc_power, 12, LV_PART_MAIN);
  lv_obj_set_style_arc_width(g_arc_power, 12, LV_PART_INDICATOR);
  lv_obj_set_style_arc_color(g_arc_power, lv_color_hex(kHexArcTrack), LV_PART_MAIN);
  lv_obj_set_style_arc_color(g_arc_power, PowerZoneColor(core::PowerZone::kRecovery),
                             LV_PART_INDICATOR);
  lv_obj_set_style_arc_rounded(g_arc_power, true, LV_PART_MAIN);
  lv_obj_set_style_arc_rounded(g_arc_power, true, LV_PART_INDICATOR);
  lv_obj_set_style_bg_opa(g_arc_power, LV_OPA_TRANSP, LV_PART_KNOB);
  lv_obj_set_style_pad_all(g_arc_power, 0, LV_PART_KNOB);

  // Top connection indicator dots: Trainer (T), Heart Rate (H), Wi-Fi/DIRCON (W).
  g_dot_trainer = CreateStatusDotChip(scr, -36, -68, "T");
  g_dot_hr = CreateStatusDotChip(scr, 0, -68, "H");
  g_dot_wifi = CreateStatusDotChip(scr, 36, -68, "W");

  // Center large power readout.
  g_lbl_watts = lv_label_create(scr);
  lv_label_set_text(g_lbl_watts, "--");
  lv_obj_set_style_text_font(g_lbl_watts, &lv_font_montserrat_48, 0);
  lv_obj_set_style_text_color(g_lbl_watts, lv_color_hex(kHexTextWhite), 0);
  lv_obj_align(g_lbl_watts, LV_ALIGN_CENTER, 0, -18);

  lv_obj_t* lbl_w = lv_label_create(scr);
  lv_label_set_text(lbl_w, "WATTS");
  lv_obj_set_style_text_font(lbl_w, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(lbl_w, lv_color_hex(kHexTextMuted), 0);
  lv_obj_align(lbl_w, LV_ALIGN_CENTER, 0, 14);

  // Lower-left Cadence readout.
  g_lbl_cadence = lv_label_create(scr);
  lv_label_set_text(g_lbl_cadence, "--");
  lv_obj_set_style_text_font(g_lbl_cadence, &lv_font_montserrat_24, 0);
  lv_obj_set_style_text_color(g_lbl_cadence, lv_color_hex(kHexCyan), 0);
  lv_obj_align(g_lbl_cadence, LV_ALIGN_CENTER, -44, 46);

  lv_obj_t* lbl_rpm = lv_label_create(scr);
  lv_label_set_text(lbl_rpm, "RPM");
  lv_obj_set_style_text_font(lbl_rpm, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(lbl_rpm, lv_color_hex(kHexTextDim), 0);
  lv_obj_align(lbl_rpm, LV_ALIGN_CENTER, -44, 68);

  // Lower-right Heart Rate readout.
  g_lbl_hr = lv_label_create(scr);
  lv_label_set_text(g_lbl_hr, "--");
  lv_obj_set_style_text_font(g_lbl_hr, &lv_font_montserrat_24, 0);
  lv_obj_set_style_text_color(g_lbl_hr, lv_color_hex(kHexRed), 0);
  lv_obj_align(g_lbl_hr, LV_ALIGN_CENTER, 44, 46);

  lv_obj_t* lbl_bpm = lv_label_create(scr);
  lv_label_set_text(lbl_bpm, "BPM");
  lv_obj_set_style_text_font(lbl_bpm, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(lbl_bpm, lv_color_hex(kHexTextDim), 0);
  lv_obj_align(lbl_bpm, LV_ALIGN_CENTER, 44, 68);
}

void BuildStatusScreen() {
  lv_obj_t* scr = CreateBaseScreen(core::ScreenId::kStatus);

  lv_obj_t* title = lv_label_create(scr);
  lv_label_set_text(title, "Bridge Status");
  lv_obj_set_style_text_font(title, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(title, lv_color_hex(kHexCyan), 0);
  lv_obj_align(title, LV_ALIGN_CENTER, 0, -90);
  lv_obj_add_flag(title, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(title, OnStatusDiagClicked, LV_EVENT_CLICKED, nullptr);

  // State badge.
  g_lbl_state_badge = lv_label_create(scr);
  lv_label_set_text(g_lbl_state_badge, "IDLE");
  lv_obj_set_style_text_font(g_lbl_state_badge, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(g_lbl_state_badge, lv_color_hex(kHexAmber), 0);
  lv_obj_set_style_bg_color(g_lbl_state_badge, lv_color_hex(kHexRowBg), 0);
  lv_obj_set_style_bg_opa(g_lbl_state_badge, LV_OPA_100, 0);
  lv_obj_set_style_radius(g_lbl_state_badge, 10, 0);
  lv_obj_set_style_pad_hor(g_lbl_state_badge, 10, 0);
  lv_obj_set_style_pad_ver(g_lbl_state_badge, 3, 0);
  lv_obj_align(g_lbl_state_badge, LV_ALIGN_CENTER, 0, -64);

  auto make_info_label = [&](lv_coord_t y_off, lv_coord_t width, uint32_t hex_color) {
    lv_obj_t* lbl = lv_label_create(scr);
    lv_obj_set_width(lbl, width);
    lv_label_set_long_mode(lbl, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(lbl, lv_color_hex(hex_color), 0);
    lv_obj_align(lbl, LV_ALIGN_CENTER, 0, y_off);
    return lbl;
  };

  g_lbl_status_trainer = make_info_label(-38, 188, kHexTextWhite);
  lv_label_set_text(g_lbl_status_trainer, "T: --");

  g_lbl_status_hr = make_info_label(-16, 196, kHexTextWhite);
  lv_label_set_text(g_lbl_status_hr, "H: --");

  g_lbl_status_ip = make_info_label(8, 196, kHexCyan);
  lv_label_set_text(g_lbl_status_ip, "Wi-Fi connecting...");

  g_lbl_status_zwift = make_info_label(32, 180, kHexTextMuted);
  lv_label_set_text(g_lbl_status_zwift, "Zwift: waiting");

  // Bridge mode toggle pill (RAW vs FTMS) + ride-safe Wi-Fi Setup toggle pill.
  g_btn_status_mode = lv_btn_create(scr);
  lv_obj_add_style(g_btn_status_mode, &g_style_row, 0);
  lv_obj_set_size(g_btn_status_mode, 92, 25);
  lv_obj_set_style_radius(g_btn_status_mode, 12, 0);
  lv_obj_align(g_btn_status_mode, LV_ALIGN_CENTER, -36, 64);
  lv_obj_add_event_cb(g_btn_status_mode, OnToggleModeClicked, LV_EVENT_CLICKED, nullptr);

  g_lbl_status_mode = lv_label_create(g_btn_status_mode);
  lv_label_set_text(g_lbl_status_mode, "RAW 1:1");
  lv_obj_set_style_text_font(g_lbl_status_mode, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(g_lbl_status_mode, lv_color_hex(kHexCyan), 0);
  lv_obj_center(g_lbl_status_mode);

  g_btn_status_wifi = lv_btn_create(scr);
  lv_obj_add_style(g_btn_status_wifi, &g_style_row, 0);
  lv_obj_set_size(g_btn_status_wifi, 64, 25);
  lv_obj_set_style_radius(g_btn_status_wifi, 12, 0);
  lv_obj_align(g_btn_status_wifi, LV_ALIGN_CENTER, 46, 64);
  lv_obj_add_event_cb(g_btn_status_wifi, OnToggleWifiPortalClicked, LV_EVENT_CLICKED, nullptr);

  g_lbl_status_wifi = lv_label_create(g_btn_status_wifi);
  lv_label_set_text(g_lbl_status_wifi, "Wi-Fi");
  lv_obj_set_style_text_font(g_lbl_status_wifi, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(g_lbl_status_wifi, lv_color_hex(kHexTextWhite), 0);
  lv_obj_center(g_lbl_status_wifi);
}

void BuildPickerScreen(core::ScreenId id, const char* title_text, PickerScreenWidgets& widgets,
                       lv_event_cb_t row_cb, lv_event_cb_t auto_cb) {
  lv_obj_t* scr = CreateBaseScreen(id);
  widgets.screen = scr;

  lv_obj_t* title = lv_label_create(scr);
  lv_label_set_text(title, title_text);
  lv_obj_set_style_text_font(title, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(title, lv_color_hex(kHexCyan), 0);
  lv_obj_align(title, LV_ALIGN_CENTER, 0, -94);

  widgets.lbl_sub = lv_label_create(scr);
  lv_label_set_text(widgets.lbl_sub, "Auto");
  lv_obj_set_style_text_font(widgets.lbl_sub, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(widgets.lbl_sub, lv_color_hex(kHexTextMuted), 0);
  lv_obj_align(widgets.lbl_sub, LV_ALIGN_CENTER, 0, -76);

  widgets.lbl_empty = lv_label_create(scr);
  lv_label_set_text(widgets.lbl_empty, "Scanning...");
  lv_obj_set_style_text_font(widgets.lbl_empty, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(widgets.lbl_empty, lv_color_hex(kHexTextDim), 0);
  lv_obj_align(widgets.lbl_empty, LV_ALIGN_CENTER, 0, -8);

  for (std::size_t i = 0; i < kPickerVisibleRows; ++i) {
    lv_obj_t* btn = lv_btn_create(scr);
    lv_obj_add_style(btn, &g_style_row, 0);
    lv_obj_set_size(btn, 174, 25);
    const lv_coord_t y_off = static_cast<lv_coord_t>(-48 + static_cast<int>(i) * 28);
    lv_obj_align(btn, LV_ALIGN_CENTER, 0, y_off);
    lv_obj_add_event_cb(btn, row_cb, LV_EVENT_CLICKED, reinterpret_cast<void*>(i));
    lv_obj_add_flag(btn, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t* lbl_name = lv_label_create(btn);
    lv_obj_set_width(lbl_name, 122);
    lv_label_set_long_mode(lbl_name, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_font(lbl_name, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(lbl_name, lv_color_hex(kHexTextWhite), 0);
    lv_obj_align(lbl_name, LV_ALIGN_LEFT_MID, 0, 0);

    lv_obj_t* lbl_rssi = lv_label_create(btn);
    lv_obj_set_style_text_font(lbl_rssi, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(lbl_rssi, lv_color_hex(kHexTextMuted), 0);
    lv_obj_align(lbl_rssi, LV_ALIGN_RIGHT_MID, 0, 0);

    widgets.rows[i].btn = btn;
    widgets.rows[i].lbl_name = lbl_name;
    widgets.rows[i].lbl_rssi = lbl_rssi;
  }

  // Bottom action pills: Scan & Auto.
  widgets.btn_scan = lv_btn_create(scr);
  lv_obj_add_style(widgets.btn_scan, &g_style_pill_btn, 0);
  lv_obj_set_size(widgets.btn_scan, 70, 26);
  lv_obj_set_style_bg_color(widgets.btn_scan, lv_color_hex(kHexBtnScanBg), 0);
  lv_obj_align(widgets.btn_scan, LV_ALIGN_CENTER, -38, 68);
  lv_obj_add_event_cb(widgets.btn_scan, OnRescanClicked, LV_EVENT_CLICKED, nullptr);

  widgets.lbl_scan = lv_label_create(widgets.btn_scan);
  lv_label_set_text(widgets.lbl_scan, "Scan");
  lv_obj_set_style_text_font(widgets.lbl_scan, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(widgets.lbl_scan, lv_color_hex(kHexTextWhite), 0);
  lv_obj_center(widgets.lbl_scan);

  widgets.btn_auto = lv_btn_create(scr);
  lv_obj_add_style(widgets.btn_auto, &g_style_pill_btn, 0);
  lv_obj_set_size(widgets.btn_auto, 70, 26);
  lv_obj_set_style_bg_color(widgets.btn_auto, lv_color_hex(kHexBtnAutoBg), 0);
  lv_obj_align(widgets.btn_auto, LV_ALIGN_CENTER, 38, 68);
  lv_obj_add_event_cb(widgets.btn_auto, auto_cb, LV_EVENT_CLICKED, nullptr);

  widgets.lbl_auto = lv_label_create(widgets.btn_auto);
  lv_label_set_text(widgets.lbl_auto, "Auto");
  lv_obj_set_style_text_font(widgets.lbl_auto, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(widgets.lbl_auto, lv_color_hex(kHexTextWhite), 0);
  lv_obj_center(widgets.lbl_auto);
}

void UpdateDashboard(const UiSnapshot& s) {
  // Status dots: T (Trainer), H (HR), W (Wi-Fi/DIRCON/Zwift).
  const uint32_t t_col = s.trainer_connected ? kHexGreen : (s.ble_scanning ? kHexAmber : kHexDotInactive);
  const uint32_t h_col = s.hr_connected ? kHexGreen : (s.ble_scanning ? kHexAmber : kHexDotInactive);
  const uint32_t w_col = s.wifi_portal_active
                             ? kHexAmber
                             : (s.dircon_client_connected
                                    ? kHexGreen
                                    : (s.dircon_ready ? kHexCyan
                                                      : (s.wifi_connected ? kHexAmber
                                                                          : kHexDotInactive)));

  lv_obj_set_style_bg_color(g_dot_trainer, lv_color_hex(t_col), 0);
  lv_obj_set_style_bg_color(g_dot_hr, lv_color_hex(h_col), 0);
  lv_obj_set_style_bg_color(g_dot_wifi, lv_color_hex(w_col), 0);

  // Power arc & big Watts.
  char buf[16];
  if (s.has_power) {
    const uint8_t pct = core::PowerArcPercent(s.power_watts, core::kDefaultGaugeMaxWatts);
    const core::PowerZone zone = core::ClassifyPowerZone(s.power_watts);
    lv_arc_set_value(g_arc_power, pct);
    lv_obj_set_style_arc_color(g_arc_power, PowerZoneColor(zone), LV_PART_INDICATOR);
    std::snprintf(buf, sizeof(buf), "%d", static_cast<int>(s.power_watts));
    lv_label_set_text(g_lbl_watts, buf);
  } else {
    lv_arc_set_value(g_arc_power, 0);
    lv_obj_set_style_arc_color(g_arc_power, PowerZoneColor(core::PowerZone::kRecovery),
                               LV_PART_INDICATOR);
    lv_label_set_text(g_lbl_watts, "--");
  }

  // Cadence & HR.
  if (s.has_cadence) {
    std::snprintf(buf, sizeof(buf), "%u", static_cast<unsigned>(s.cadence_rpm));
    lv_label_set_text(g_lbl_cadence, buf);
  } else {
    lv_label_set_text(g_lbl_cadence, "--");
  }

  if (s.has_hr) {
    std::snprintf(buf, sizeof(buf), "%u", static_cast<unsigned>(s.heart_rate_bpm));
    lv_label_set_text(g_lbl_hr, buf);
  } else {
    lv_label_set_text(g_lbl_hr, "--");
  }
}

void UpdateStatus(const UiSnapshot& s) {
  if (s.wifi_portal_active) {
    lv_label_set_text(g_lbl_state_badge, "WIFI_SETUP");
    lv_obj_set_style_text_color(g_lbl_state_badge, lv_color_hex(kHexAmber), 0);
  } else {
    lv_label_set_text(g_lbl_state_badge, core::BridgeStateName(s.state));
    uint32_t state_col = kHexAmber;
    if (s.state == core::BridgeState::kBridging) {
      state_col = kHexGreen;
    } else if (s.state == core::BridgeState::kDirconAdvertising ||
               s.state == core::BridgeState::kBleConnected) {
      state_col = kHexCyan;
    }
    lv_obj_set_style_text_color(g_lbl_state_badge, lv_color_hex(state_col), 0);
  }

  char buf[56];
  if (s.trainer_connected) {
    if (s.trainer_protocol[0] != '\0') {
      std::snprintf(buf, sizeof(buf), "T: %s [%s]",
                    s.trainer_name[0] != '\0' ? s.trainer_name : "Trainer", s.trainer_protocol);
    } else {
      std::snprintf(buf, sizeof(buf), "T: %s",
                    s.trainer_name[0] != '\0' ? s.trainer_name : "Trainer");
    }
    lv_obj_set_style_text_color(g_lbl_status_trainer, lv_color_hex(kHexGreen), 0);
  } else {
    std::snprintf(buf, sizeof(buf), "T: %s", s.ble_scanning ? "Scanning..." : "--");
    lv_obj_set_style_text_color(g_lbl_status_trainer, lv_color_hex(kHexAmber), 0);
  }
  lv_label_set_text(g_lbl_status_trainer, buf);

  if (s.hr_connected) {
    std::snprintf(buf, sizeof(buf), "H: %s", s.hr_name[0] != '\0' ? s.hr_name : "HR");
    lv_obj_set_style_text_color(g_lbl_status_hr, lv_color_hex(kHexGreen), 0);
  } else {
    std::snprintf(buf, sizeof(buf), "H: %s", s.ble_scanning ? "Scanning..." : "--");
    lv_obj_set_style_text_color(g_lbl_status_hr, lv_color_hex(kHexAmber), 0);
  }
  lv_label_set_text(g_lbl_status_hr, buf);

  if (s.wifi_portal_active) {
    lv_label_set_text(g_lbl_status_ip, "AP: BikeBridge-Setup");
    lv_obj_set_style_text_color(g_lbl_status_ip, lv_color_hex(kHexAmber), 0);
    lv_label_set_text(g_lbl_status_zwift, "http://192.168.4.1");
    lv_obj_set_style_text_color(g_lbl_status_zwift, lv_color_hex(kHexCyan), 0);
  } else {
    lv_obj_set_style_text_color(g_lbl_status_ip, lv_color_hex(kHexCyan), 0);
    if (s.ip_text[0] != '\0') {
      lv_label_set_text(g_lbl_status_ip, s.ip_text);
    } else {
      lv_label_set_text(g_lbl_status_ip, "Wi-Fi connecting...");
    }

    if (s.dircon_client_connected) {
      std::snprintf(buf, sizeof(buf), "Zwift OK  %lu/%lu",
                    static_cast<unsigned long>(s.rx_frames),
                    static_cast<unsigned long>(s.tx_frames));
      lv_obj_set_style_text_color(g_lbl_status_zwift, lv_color_hex(kHexGreen), 0);
    } else if (s.dircon_ready) {
      std::snprintf(buf, sizeof(buf), "Zwift: ready :36866");
      lv_obj_set_style_text_color(g_lbl_status_zwift, lv_color_hex(kHexTextMuted), 0);
    } else {
      std::snprintf(buf, sizeof(buf), "Zwift: offline");
      lv_obj_set_style_text_color(g_lbl_status_zwift, lv_color_hex(kHexTextDim), 0);
    }
    lv_label_set_text(g_lbl_status_zwift, buf);
  }

  const bool is_raw = (s.bridge_mode == core::BridgeMode::kRawPassthrough);
  lv_label_set_text(g_lbl_status_mode, is_raw ? "RAW 1:1" : "FTMS");
  lv_obj_set_style_bg_color(g_btn_status_mode,
                            lv_color_hex(is_raw ? kHexRowLockedBg : kHexRowBg), 0);
  lv_obj_set_style_border_color(g_btn_status_mode, lv_color_hex(is_raw ? kHexCyan : kHexAmber), 0);
  lv_obj_set_style_text_color(g_lbl_status_mode, lv_color_hex(is_raw ? kHexCyan : kHexAmber), 0);

  if (s.wifi_portal_active) {
    lv_label_set_text(g_lbl_status_wifi, "Exit");
    lv_obj_set_style_bg_color(g_btn_status_wifi, lv_color_hex(kHexRowBg), 0);
    lv_obj_set_style_border_color(g_btn_status_wifi, lv_color_hex(kHexAmber), 0);
    lv_obj_set_style_text_color(g_lbl_status_wifi, lv_color_hex(kHexAmber), 0);
  } else if (s.dircon_client_connected) {
    lv_label_set_text(g_lbl_status_wifi, "Wi-Fi");
    lv_obj_set_style_bg_color(g_btn_status_wifi, lv_color_hex(kHexRowBg), 0);
    lv_obj_set_style_border_color(g_btn_status_wifi, lv_color_hex(kHexDotInactive), 0);
    lv_obj_set_style_text_color(g_lbl_status_wifi, lv_color_hex(kHexTextDim), 0);
  } else {
    lv_label_set_text(g_lbl_status_wifi, "Wi-Fi");
    lv_obj_set_style_bg_color(g_btn_status_wifi, lv_color_hex(kHexRowBg), 0);
    lv_obj_set_style_border_color(g_btn_status_wifi, lv_color_hex(kHexCyan), 0);
    lv_obj_set_style_text_color(g_lbl_status_wifi, lv_color_hex(kHexTextWhite), 0);
  }
}

void UpdatePicker(PickerScreenWidgets& w, const core::BleDeviceList& list,
                  const char* connected_mac, const char* preferred_mac, bool scanning) {
  const bool is_locked = (preferred_mac != nullptr && preferred_mac[0] != '\0');
  if (scanning) {
    lv_label_set_text(w.lbl_sub, is_locked ? "Locked (scanning)" : "Auto (scanning)");
    lv_label_set_text(w.lbl_scan, "...");
  } else {
    lv_label_set_text(w.lbl_sub, is_locked ? "Locked (tap to switch)" : "Auto (tap to lock)");
    lv_label_set_text(w.lbl_scan, "Scan");
  }

  lv_obj_set_style_bg_color(w.btn_auto,
                            lv_color_hex(is_locked ? kHexBtnAutoBg : kHexBtnAutoActiveBg), 0);

  const std::size_t count = list.Count() < kPickerVisibleRows ? list.Count() : kPickerVisibleRows;
  w.visible_count = count;

  if (count == 0) {
    lv_label_set_text(w.lbl_empty, scanning ? "Scanning..." : "No sensors found");
    lv_obj_clear_flag(w.lbl_empty, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(w.lbl_empty, LV_OBJ_FLAG_HIDDEN);
  }

  char name_buf[32];
  char rssi_buf[12];
  for (std::size_t i = 0; i < kPickerVisibleRows; ++i) {
    if (i < count) {
      const auto& dev = list.At(i);
      w.row_data[i] = dev;

      const bool is_conn =
          (connected_mac != nullptr && connected_mac[0] != '\0' &&
           core::MacEqualsIgnoreCase(dev.mac, connected_mac));
      const bool is_pref =
          (preferred_mac != nullptr && preferred_mac[0] != '\0' &&
           core::MacEqualsIgnoreCase(dev.mac, preferred_mac));

      const char* prefix = is_conn ? "* " : (is_pref ? "> " : "");
      std::snprintf(name_buf, sizeof(name_buf), "%s%s", prefix, dev.name);
      std::snprintf(rssi_buf, sizeof(rssi_buf), "%d", static_cast<int>(dev.rssi));

      lv_label_set_text(w.rows[i].lbl_name, name_buf);
      lv_label_set_text(w.rows[i].lbl_rssi, rssi_buf);

      uint32_t bg_hex = kHexRowBg;
      uint32_t bd_hex = kHexRowBorder;
      if (is_conn) {
        bg_hex = kHexRowConnectedBg;
        bd_hex = kHexRowConnectedBorder;
      } else if (is_pref) {
        bg_hex = kHexRowLockedBg;
        bd_hex = kHexRowLockedBorder;
      }
      lv_obj_set_style_bg_color(w.rows[i].btn, lv_color_hex(bg_hex), 0);
      lv_obj_set_style_border_color(w.rows[i].btn, lv_color_hex(bd_hex), 0);
      lv_obj_clear_flag(w.rows[i].btn, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_add_flag(w.rows[i].btn, LV_OBJ_FLAG_HIDDEN);
    }
  }
}

}  // namespace

void ShowSplash() {
  InitStyles();
  if (g_splash_active && g_scr_splash != nullptr) {
    return;
  }

  g_scr_splash = lv_obj_create(nullptr);
  lv_obj_add_style(g_scr_splash, &g_style_scr, 0);
  lv_obj_clear_flag(g_scr_splash, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(g_scr_splash, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(g_scr_splash, OnSplashClicked, LV_EVENT_CLICKED, nullptr);

  lv_obj_t* img = lv_img_create(g_scr_splash);
  lv_img_set_src(img, &assets::kSplashLogo);
  lv_obj_center(img);
  lv_obj_clear_flag(img, LV_OBJ_FLAG_CLICKABLE);

  g_splash_active = true;
  g_splash_dismiss_requested = false;
  lv_scr_load(g_scr_splash);
}

void DismissSplash(core::ScreenId target) {
  if (!g_splash_active) {
    return;
  }
  const std::size_t idx = static_cast<std::size_t>(target);
  if (idx >= kScreenCount || g_screens[idx] == nullptr) {
    return;
  }
  g_splash_active = false;
  g_splash_dismiss_requested = false;
  g_scr_splash = nullptr;
  g_current_screen = target;
  lv_scr_load_anim(g_screens[idx], LV_SCR_LOAD_ANIM_FADE_ON, kSplashFadeMs, 0, true);
}

bool IsSplashActive() { return g_splash_active; }

bool ConsumeSplashDismissRequest() {
  if (!g_splash_dismiss_requested) {
    return false;
  }
  g_splash_dismiss_requested = false;
  return true;
}

void Init() {
  InitStyles();
  BuildDashboardScreen();
  BuildStatusScreen();
  BuildPickerScreen(core::ScreenId::kTrainerPicker, "Trainers", g_trainer_picker,
                    OnTrainerRowClicked, OnAutoTrainerClicked);
  BuildPickerScreen(core::ScreenId::kHrPicker, "Heart Rate", g_hr_picker, OnHrRowClicked,
                    OnAutoHrClicked);

  g_current_screen = core::ScreenId::kDashboard;
  if (!g_splash_active) {
    lv_scr_load(g_screens[0]);
  }
}

void Update(const UiSnapshot& snapshot) {
  UpdateDashboard(snapshot);
  UpdateStatus(snapshot);
  UpdatePicker(g_trainer_picker, snapshot.trainers, snapshot.connected_trainer_mac,
               snapshot.preferred_trainer_mac, snapshot.ble_scanning);
  UpdatePicker(g_hr_picker, snapshot.hrs, snapshot.connected_hr_mac, snapshot.preferred_hr_mac,
               snapshot.ble_scanning);
}

void SetSuppressInput(bool suppress) { g_suppress_input = suppress; }

bool PopAction(UiAction& out) {
  if (g_pending_action.type == ActionType::kNone) {
    return false;
  }
  out = g_pending_action;
  g_pending_action = UiAction{};
  return true;
}

void NavigateNext() {
  if (!g_suppress_input && !g_splash_active) {
    SwitchScreen(core::NextScreen(g_current_screen), LV_SCR_LOAD_ANIM_MOVE_LEFT);
  }
}

void NavigatePrev() {
  if (!g_suppress_input && !g_splash_active) {
    SwitchScreen(core::PrevScreen(g_current_screen), LV_SCR_LOAD_ANIM_MOVE_RIGHT);
  }
}

void ShowScreen(core::ScreenId target) {
  if (g_splash_active) {
    return;
  }
  const std::size_t idx = static_cast<std::size_t>(target);
  if (idx >= kScreenCount || g_screens[idx] == nullptr || target == g_current_screen) {
    return;
  }
  g_current_screen = target;
  lv_scr_load(g_screens[idx]);
}

core::ScreenId CurrentScreen() { return g_current_screen; }

}  // namespace bikebridge::ui
