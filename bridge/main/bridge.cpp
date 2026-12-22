#include "audio.hpp"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "ethernet.hpp"
#include "freertos/FreeRTOS.h"
#include "freertos/projdefs.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "i2c.hpp"
#include <sys/lock.h>
#include <sys/param.h>
#include <unistd.h>

#include "ble.hpp"
#include "lvgl_port.hpp"
#include "system.hpp"
#include "ui.hpp"
#include "weather_mqtt.hpp"

static size_t heap_last = 0;

static void log_heap(const char *stage) {
    const size_t free_now = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    const int used = heap_last == 0
                         ? 0
                         : static_cast<int>(heap_last) -
                               static_cast<int>(free_now);
    heap_last = free_now;
    ESP_LOGW("Heap",
             "%-8s internal free %6u, used %6d, largest block %6u, psram "
             "free %u",
             stage, free_now, used,
             heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
             heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}

extern "C" void app_main(void) {
    log_heap("boot");
    system_init();
    log_heap("system");

    static Ethernet eth = Ethernet();
    eth.init();
    log_heap("ethernet");

    static WeatherMQTT mqtt = WeatherMQTT();
    system_ota_start(mqtt);
    mqtt.init();
    log_heap("mqtt");

    if (system_in_safe_mode()) {
        system_enter_safe_mode();
    }

    static BLE ble = BLE();
    ble.init();
    log_heap("ble");

    static I2C i2c = I2C();
    i2c.init();
    log_heap("i2c");

    static Audio audio = Audio(i2c);
    static LVGLPort lvgl_port = LVGLPort(i2c);
    const esp_err_t lvgl_err = lvgl_port.init();
    log_heap("lvgl");
    if (lvgl_err == ESP_OK) {
        auto brightness_func = [](uint8_t v) { lvgl_port.set_brightness(v); };
        ui::demo::callbacks demo_cbs = {
            .set_brightness = brightness_func,
        };

        lv_lock();
        ui::init(lvgl_port.get_lv_display());
        ui::demo::set_callbacks(demo_cbs);
        ui::demo::show();
        lv_unlock();
        log_heap("ui");
    }

    if (audio.init() == ESP_OK) {
        audio.play_music();
        vTaskDelay(pdMS_TO_TICKS(5000));
        audio.stop_music();
    }
    vTaskDelay(pdMS_TO_TICKS(15000));
    log_heap("settled");
}
