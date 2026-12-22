#include "lvgl_port.hpp"
#include "display.hpp"
#include "driver/ppa.h"
#include "esp_check.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_ops.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "lvgl.h"
#include <sys/unistd.h>

#include <cassert>

static constexpr char TAG[] = "LVGLPort";

// number of display lines in each draw buffer
static constexpr uint32_t LVGL_DRAW_BUF_LINES = (MIPI_DSI_LCD_V_RES / 128);
static constexpr uint64_t LVGL_TICK_PERIOD_MS = 2;
static constexpr uint32_t LVGL_TASK_STACK_SIZE = (8 * 1024);
static constexpr uint32_t LVGL_TASK_PRIORITY = 2;
static constexpr uint32_t LVGL_TASK_MAX_DELAY_MS = 500;
static constexpr uint32_t LVGL_TASK_MIN_DELAY_MS = (1000 / CONFIG_FREERTOS_HZ);

static constexpr size_t FRAME_BUFFER_SIZE =
    MIPI_DSI_LCD_H_RES * MIPI_DSI_LCD_V_RES * sizeof(lv_color_t);

static ppa_client_handle_t ppa_srm = nullptr;
static void *frame_buffer = nullptr;

LVGLPort::LVGLPort(I2C &i2c)
    : display(i2c), lv_display(nullptr), lv_touch(nullptr), lv_cursor(nullptr),
      tick_timer(nullptr), lv_task(nullptr), buf1(nullptr), buf2(nullptr) {}

LVGLPort::~LVGLPort() {
    if (tick_timer != nullptr) {
        esp_timer_stop(tick_timer);
        esp_timer_delete(tick_timer);
    }
    if (lv_is_initialized()) {
        lv_lock();
        if (lv_task != nullptr) {
            vTaskDelete(lv_task);
        }
        lv_unlock();
        lv_deinit();
    }
    if (ppa_srm != nullptr) {
        ppa_unregister_client(ppa_srm);
    }
    heap_caps_free(buf1);
    heap_caps_free(buf2);
}

static void lvgl_flush_cb(lv_display_t *disp, const lv_area_t *area,
                          uint8_t *px_map) {
    lv_area_t a = *area;
    lv_display_rotate_area(disp, &a);

    ppa_srm_oper_config_t srm = {};
    srm.in.buffer = px_map;
    srm.in.pic_w = lv_area_get_width(area);
    srm.in.pic_h = lv_area_get_height(area);
    srm.in.block_w = srm.in.pic_w;
    srm.in.block_h = srm.in.pic_h;
    srm.in.srm_cm = PPA_SRM_COLOR_MODE_RGB888;
    srm.out.buffer = frame_buffer;
    srm.out.buffer_size = FRAME_BUFFER_SIZE;
    srm.out.pic_w = MIPI_DSI_LCD_H_RES;
    srm.out.pic_h = MIPI_DSI_LCD_V_RES;
    srm.out.block_offset_x = a.x1;
    srm.out.block_offset_y = a.y1;
    srm.out.srm_cm = PPA_SRM_COLOR_MODE_RGB888;
    srm.rotation_angle =
        static_cast<ppa_srm_rotation_angle_t>(lv_display_get_rotation(disp));
    srm.scale_x = 1.0f;
    srm.scale_y = 1.0f;
    srm.mode = PPA_TRANS_MODE_NON_BLOCKING;
    srm.user_data = disp;
    ESP_ERROR_CHECK(ppa_do_scale_rotate_mirror(ppa_srm, &srm));
}

static bool notify_ppa_flush_ready(ppa_client_handle_t client,
                                   ppa_event_data_t *event_data,
                                   void *user_data) {
    lv_display_flush_ready(static_cast<lv_display_t *>(user_data));
    return false;
}

static void lvgl_touch_cb(lv_indev_t *indev, lv_indev_data_t *data) {
    esp_lcd_touch_handle_t tp =
        static_cast<esp_lcd_touch_handle_t>(lv_indev_get_user_data(indev));
    esp_lcd_touch_point_data_t point;
    uint8_t cnt = 0;
    esp_lcd_touch_read_data(tp);
    esp_lcd_touch_get_data(tp, &point, &cnt, 1);
    if (cnt > 0) {
        data->point.x = point.x;
        data->point.y = point.y;
        data->state = LV_INDEV_STATE_PRESSED;
    } else {
        data->state = LV_INDEV_STATE_RELEASED;
    }
}

static void increase_lvgl_tick(void *arg) { lv_tick_inc(LVGL_TICK_PERIOD_MS); }

static void lvgl_port_task(void *arg) {
    ESP_LOGI(TAG, "Starting LVGL task");
    uint32_t time_till_next_ms = 0;
    UBaseType_t lowest_free = UINT32_MAX;
    while (true) {
        lv_lock();
        time_till_next_ms = lv_timer_handler();
        lv_unlock();
        UBaseType_t free_bytes = uxTaskGetStackHighWaterMark(nullptr);
        if (free_bytes < lowest_free) {
            lowest_free = free_bytes;
            ESP_LOGI(TAG, "LVGL stack: %u of %" PRIu32 " bytes free at lowest",
                     free_bytes, LVGL_TASK_STACK_SIZE);
        }
        // in case of triggering a task watch dog time out
        time_till_next_ms = MAX(time_till_next_ms, LVGL_TASK_MIN_DELAY_MS);
        // in case of lvgl display not ready yet
        time_till_next_ms = MIN(time_till_next_ms, LVGL_TASK_MAX_DELAY_MS);
        usleep(1000 * time_till_next_ms);
    }
}

esp_err_t LVGLPort::init() {

    ESP_RETURN_ON_ERROR(display.init(), TAG, "init display failed");
    esp_lcd_panel_handle_t panel = display.get_panel_handle();

    lv_init();
    lv_display = lv_display_create(MIPI_DSI_LCD_H_RES, MIPI_DSI_LCD_V_RES);
    lv_display_set_color_format(lv_display, LV_COLOR_FORMAT_RGB888);

    size_t alignment = 1;

    size_t draw_buffer_sz =
        MIPI_DSI_LCD_H_RES * LVGL_DRAW_BUF_LINES * sizeof(lv_color_t);

    buf1 = heap_caps_aligned_calloc(alignment, 1, draw_buffer_sz,
                                    MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    assert(buf1);
    buf2 = heap_caps_aligned_calloc(alignment, 1, draw_buffer_sz,
                                    MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    assert(buf2);

    lv_display_set_buffers(lv_display, buf1, buf2, draw_buffer_sz,
                           LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(lv_display, lvgl_flush_cb);

    ESP_RETURN_ON_ERROR(
        esp_lcd_dpi_panel_get_frame_buffer(panel, 1, &frame_buffer), TAG,
        "get frame buffer failed");

    ppa_client_config_t ppa_cfg = {};
    ppa_cfg.oper_type = PPA_OPERATION_SRM;
    ESP_RETURN_ON_ERROR(ppa_register_client(&ppa_cfg, &ppa_srm), TAG,
                        "register PPA client failed");

    ppa_event_callbacks_t ppa_cbs = {};
    ppa_cbs.on_trans_done = notify_ppa_flush_ready;
    ESP_RETURN_ON_ERROR(ppa_client_register_event_callbacks(ppa_srm, &ppa_cbs),
                        TAG, "register PPA callbacks failed");

    ESP_LOGI(TAG, "Use esp_timer as LVGL tick timer");
    const esp_timer_create_args_t lvgl_tick_timer_args = {
        .callback = &increase_lvgl_tick,
        .arg = nullptr,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "lvgl_tick",
        .skip_unhandled_events = false,
    };
    ESP_RETURN_ON_ERROR(esp_timer_create(&lvgl_tick_timer_args, &tick_timer),
                        TAG, "create LVGL tick timer failed");
    ESP_RETURN_ON_ERROR(
        esp_timer_start_periodic(tick_timer, LVGL_TICK_PERIOD_MS * 1000), TAG,
        "start LVGL tick timer failed");

    lv_touch = lv_indev_create();
    lv_indev_set_type(lv_touch, LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(lv_touch, lv_display);
    lv_indev_set_user_data(lv_touch, display.get_touch_handle());
    lv_indev_set_read_cb(lv_touch, lvgl_touch_cb);

    lv_cursor = lv_obj_create(lv_layer_sys());
    lv_obj_remove_style_all(lv_cursor);
    lv_obj_set_size(lv_cursor, 20, 20);
    lv_obj_set_style_radius(lv_cursor, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(lv_cursor, lv_palette_main(LV_PALETTE_RED), 0);
    lv_obj_set_style_bg_opa(lv_cursor, LV_OPA_30, 0);
    lv_indev_set_cursor(lv_touch, lv_cursor);

    xTaskCreate(lvgl_port_task, "LVGL", LVGL_TASK_STACK_SIZE, NULL,
                LVGL_TASK_PRIORITY, &lv_task);

    return ESP_OK;
}

lv_display_t *LVGLPort::get_lv_display(void) { return lv_display; }

void LVGLPort::set_brightness(uint8_t level) { display.set_brightness(level); }
