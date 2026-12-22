#include "ui.hpp"
#include "include/lvgl/lv_types.h"

static lv_display_t *display = nullptr;

void ui::init(lv_display_t *disp) {
    display = disp;
    lv_theme_default_init(display, lv_palette_main(LV_PALETTE_BLUE),
                          lv_palette_main(LV_PALETTE_RED),
                          LV_THEME_DEFAULT_DARK, &lv_font_montserrat_16);
    lv_display_set_rotation(display, LV_DISPLAY_ROTATION_270);
}

void ui::rotate_display(lv_display_rotation_t rotation) {
    if (display) {
        lv_display_set_rotation(display, rotation);
    }
}
