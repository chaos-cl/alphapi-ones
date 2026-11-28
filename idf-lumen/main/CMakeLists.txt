file(GLOB APP_SRC "apps/*.c")

idf_component_register(
    SRCS "main.c" "port_lumen.c" ${APP_SRC}
    INCLUDE_DIRS "." "apps"
    REQUIRES lumen st7789 sc7a20 nvs_flash esp_timer driver netmgr weather
)
