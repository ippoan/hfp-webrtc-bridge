set(srcs main.c hfp.c)
if(CONFIG_BRIDGE_LINK_WS)
    list(APPEND srcs link_ws.c)
else()
    list(APPEND srcs link_usb.c)
endif()

idf_component_register(SRCS ${srcs}
    INCLUDE_DIRS "."
    PRIV_REQUIRES bt nvs_flash esp_driver_uart esp_wifi esp_netif esp_event mbedtls)
