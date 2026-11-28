idf_component_register(
    SRCS "weather.c" "weather_codes.c"
    INCLUDE_DIRS "include"
    REQUIRES netmgr json esp_http_client esp-tls mbedtls
)
