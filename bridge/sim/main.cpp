#include "lvgl.h"
#include "ui.hpp"
#include <SDL3/SDL.h>

#define HORIZONTAL

#ifdef HORIZONTAL
static constexpr int32_t H_RES = 1280;
static constexpr int32_t V_RES = 800;
#else
static constexpr int32_t H_RES = 800;
static constexpr int32_t V_RES = 1280;
#endif
static constexpr int32_t BUF_LINES = V_RES / 10;

static SDL_Renderer *renderer;
static SDL_Texture *texture;
static lv_point_t mouse_pos;
static bool mouse_down;

static uint8_t rot_buf[H_RES * BUF_LINES * 3];

static void flush_cb(lv_display_t *disp, const lv_area_t *area,
                     uint8_t *px_map) {
    lv_display_rotation_t rot = lv_display_get_rotation(disp);
    lv_area_t a = *area;
    uint32_t stride = lv_area_get_width(&a) * 3;

    if (rot != LV_DISPLAY_ROTATION_0) {
        lv_color_format_t cf = lv_display_get_color_format(disp);
        int32_t w = lv_area_get_width(area);
        int32_t h = lv_area_get_height(area);
        uint32_t src_stride = lv_draw_buf_width_to_stride(w, cf);
        lv_display_rotate_area(disp, &a);
        stride = lv_draw_buf_width_to_stride(lv_area_get_width(&a), cf);
        lv_draw_sw_rotate(px_map, rot_buf, w, h, src_stride, stride, rot, cf);
        px_map = rot_buf;
    }

    SDL_Rect rect = {a.x1, a.y1, lv_area_get_width(&a), lv_area_get_height(&a)};
    SDL_UpdateTexture(texture, &rect, px_map, stride);

    if (lv_display_flush_is_last(disp)) {
        SDL_RenderClear(renderer);
        SDL_RenderTexture(renderer, texture, nullptr, nullptr);
        SDL_RenderPresent(renderer);
    }
    lv_display_flush_ready(disp);
}

static void mouse_read_cb(lv_indev_t *indev, lv_indev_data_t *data) {
    data->point = mouse_pos;
    data->state = mouse_down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

static bool handle_events() {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        SDL_ConvertEventToRenderCoordinates(renderer, &e);
        switch (e.type) {
        case SDL_EVENT_QUIT:
            return false;
        case SDL_EVENT_MOUSE_MOTION:
            mouse_pos = {(int32_t)e.motion.x, (int32_t)e.motion.y};
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP:
            mouse_pos = {(int32_t)e.button.x, (int32_t)e.button.y};
            mouse_down = e.button.down;
            break;
        }
    }
    return true;
}

int main() {
    SDL_Init(SDL_INIT_VIDEO);

    float scale = SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay());
    if (scale <= 0) {
        scale = 1;
    }

    SDL_Window *window = SDL_CreateWindow(
        "bridge sim", (int)(H_RES / scale), (int)(V_RES / scale),
        SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_RESIZABLE);
    renderer = SDL_CreateRenderer(window, nullptr);
    SDL_SetRenderLogicalPresentation(renderer, H_RES, V_RES,
                                     SDL_LOGICAL_PRESENTATION_LETTERBOX);
    texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_BGR24,
                                SDL_TEXTUREACCESS_STREAMING, H_RES, V_RES);

    lv_init();
    lv_tick_set_cb([]() -> uint32_t { return SDL_GetTicks(); });

    lv_display_t *disp = lv_display_create(H_RES, V_RES);
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB888);
    static uint8_t buf1[H_RES * BUF_LINES * 3];
    static uint8_t buf2[H_RES * BUF_LINES * 3];
    lv_display_set_buffers(disp, buf1, buf2, sizeof(buf1),
                           LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, flush_cb);

    lv_indev_t *mouse = lv_indev_create();
    lv_indev_set_type(mouse, LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(mouse, disp);
    lv_indev_set_read_cb(mouse, mouse_read_cb);

    auto brightness_func = [](uint8_t v) { SDL_Log("brightness %u", v); };
    ui::demo::callbacks demo_cbs = {
        .set_brightness = brightness_func,
    };
    ui::init(disp);
    ui::demo::set_callbacks(demo_cbs);
    ui::demo::show();

    while (handle_events()) {
        SDL_Delay(lv_timer_handler());
    }

    SDL_DestroyTexture(texture);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
}
