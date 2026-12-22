#include "bridge_ota.hpp"
#include "esp_app_desc.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_https_ota.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include <atomic>
#include <string.h>

namespace {

constexpr char TAG[] = "bridge_ota";
constexpr int OTA_HTTP_BUFFER_SIZE = 4096;
constexpr int OTA_PROGRESS_STEP = 128 * 1024;

std::atomic<bridge_ota_state_t> state{OTA_STATE_IDLE};
TaskHandle_t task = nullptr;

bool same_image(const esp_app_desc_t &a, const esp_app_desc_t &b) {
    return memcmp(a.app_elf_sha256, b.app_elf_sha256,
                  sizeof(a.app_elf_sha256)) == 0;
}

bool should_install(const esp_app_desc_t &incoming) {
    if (same_image(incoming, *esp_app_get_description())) {
        return false;
    }

    const esp_partition_t *invalid = esp_ota_get_last_invalid_partition();
    esp_app_desc_t rejected;
    if ((invalid != nullptr) &&
        esp_ota_get_partition_description(invalid, &rejected) == ESP_OK &&
        same_image(incoming, rejected)) {
        ESP_LOGW(TAG, "%s was rolled back before, skipping", incoming.version);
        return false;
    }

    return true;
}

esp_err_t check_and_install() {
    esp_http_client_config_t http = {};
    http.url = CONFIG_BRIDGE_OTA_URL;
    http.crt_bundle_attach = esp_crt_bundle_attach;
    http.keep_alive_enable = true;
    http.buffer_size = OTA_HTTP_BUFFER_SIZE;

    esp_https_ota_config_t cfg = {};
    cfg.http_config = &http;

    esp_https_ota_handle_t handle = nullptr;
    ESP_LOGI(TAG, "internal heap: free %u, largest block %u",
             heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));

    esp_err_t err = esp_https_ota_begin(&cfg, &handle);
    if (err != ESP_OK) {
        return err;
    }

    esp_app_desc_t incoming;
    err = esp_https_ota_get_img_desc(handle, &incoming);
    if (err != ESP_OK || !should_install(incoming)) {
        esp_https_ota_abort(handle);
        return err;
    }

    ESP_LOGW(TAG, "installing %s over %s", incoming.version,
             esp_app_get_description()->version);
    state = OTA_STATE_DOWNLOADING;

    const int total = esp_https_ota_get_image_size(handle);
    ESP_LOGW(TAG, "downloading %d bytes", total);

    int next_mark = OTA_PROGRESS_STEP;
    do {
        err = esp_https_ota_perform(handle);
        const int done = esp_https_ota_get_image_len_read(handle);
        if (done >= next_mark) {
            ESP_LOGI(TAG, "%d KB of %d KB", done / 1024, total / 1024);
            next_mark += OTA_PROGRESS_STEP;
        }
    } while (err == ESP_ERR_HTTPS_OTA_IN_PROGRESS);

    if (err != ESP_OK) {
        esp_https_ota_abort(handle);
        return err;
    }

    if (!esp_https_ota_is_complete_data_received(handle)) {
        ESP_LOGE(TAG, "image truncated at %d of %d bytes, discarding",
                 esp_https_ota_get_image_len_read(handle), total);
        esp_https_ota_abort(handle);
        return ESP_ERR_INVALID_SIZE;
    }

    err = esp_https_ota_finish(handle);
    if (err != ESP_OK) {
        return err;
    }

    ESP_LOGW(TAG, "update applied, restarting");
    esp_restart();
}

void ota_task(void * /*args*/) {
    while (true) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        state = OTA_STATE_CHECKING;
        esp_err_t err = check_and_install();
        if (err == ESP_OK) {
            state = OTA_STATE_IDLE;
        } else {
            state = OTA_STATE_FAILED;
            ESP_LOGE(TAG, "check against %s failed (%s)", CONFIG_BRIDGE_OTA_URL,
                     esp_err_to_name(err));
        }
    }
}

} // namespace

esp_err_t bridge_ota_init(void) {
    if (task != nullptr) {
        return ESP_ERR_INVALID_STATE;
    }
    if (xTaskCreate(ota_task, "bridge_ota", 8192, nullptr, 5, &task) !=
        pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t bridge_ota_check_now(void) {
    if (task == nullptr) {
        return ESP_ERR_INVALID_STATE;
    }
    xTaskNotifyGive(task);
    return ESP_OK;
}

bridge_ota_state_t bridge_ota_get_state(void) { return state; }

const char *bridge_ota_state_str(bridge_ota_state_t s) {
    switch (s) {
    case OTA_STATE_IDLE:
        return "idle";
    case OTA_STATE_CHECKING:
        return "checking";
    case OTA_STATE_DOWNLOADING:
        return "downloading";
    case OTA_STATE_FAILED:
        return "failed";
    default:
        return "unknown";
    }
}
