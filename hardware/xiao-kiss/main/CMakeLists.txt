if(NOT EXISTS "${CMAKE_CURRENT_LIST_DIR}/local_config.h")
    message(FATAL_ERROR "Copy main/local_config.example.h to main/local_config.h and fill it in")
endif()
idf_component_register(SRCS "bridge.c" "web.c" "apps.c" "app_link.c" "../../../target/ui/fbz.c"
                       EMBED_TXTFILES "index.html" "apps.html"
                       PRIV_REQUIRES bt nvs_flash esp_driver_uart esp_driver_gpio esp_wifi esp_netif
                                     esp_event esp_http_server app_update esp_timer esp_app_format)
target_compile_definitions(${COMPONENT_LIB} PRIVATE FBZ_FRAME=128)
