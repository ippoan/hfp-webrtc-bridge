idf_component_register(SRCS main.c hfp.c history.c link.c ota.c
    INCLUDE_DIRS "."
    PRIV_REQUIRES bt nvs_flash esp_driver_uart esp_timer app_update esp_app_format)
