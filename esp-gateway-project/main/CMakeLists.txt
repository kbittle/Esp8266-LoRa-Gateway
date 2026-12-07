idf_component_register(
    SRCS "main.c" "lora.c" "sk9822.c" "webserver.c" "mqtt_manager.c" "configuration.c" "logger.c" "gateway.c" "jsonw.c" "timeutil.c"
    INCLUDE_DIRS "."
    PRIV_INCLUDE_DIRS "$ENV{IDF_PATH}/components/mqtt/esp-mqtt/include"
    REQUIRES esp_http_server esp_wifi nvs_flash mqtt json mbedtls app_update lwip
    EMBED_TXTFILES "index.html"
)
