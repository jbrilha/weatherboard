idf_component_register(SRCS "lvgl_port.cpp" "lv_mem_spiram.c"
                    INCLUDE_DIRS "."
                    REQUIRES lvgl display
                    PRIV_REQUIRES esp_timer esp_driver_ppa
)
