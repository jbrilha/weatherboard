#include "esp_err.h"
#include "esp_event_base.h"
#include "mqtt_client.h"
#include "weatherboard.hpp"

#include "esp_event.h"
#include <cstddef>
#include <cstdint>

ESP_EVENT_DECLARE_BASE(BRIDGE_MQTT_EVENTS);

enum mqtt_event : int32_t {
    WEATHER_RECEIVED_EVENT,
};

using mqtt_handler_fn = void (*)(const char *data, size_t len);
using mqtt_ack_fn = void (*)(int msg_id);

class WeatherMQTT {
  public:
    WeatherMQTT();
    ~WeatherMQTT();

    esp_err_t subscribe(const char *topic, int qos, mqtt_handler_fn fn);
    void set_ack_handler(mqtt_ack_fn fn);
    esp_err_t init(void);

  private:
    esp_mqtt_client_config_t client_config;
    esp_mqtt_client_handle_t client_handle;
    bool started;
};

esp_err_t get_latest_weather(wb::weather_t *out);
esp_err_t get_latest_weather_payload(uint8_t *buf, uint8_t cap, uint8_t *len);
