idf_component_register(SRCS "main.c" "tamalib/tamalib.c" "tamalib/cpu.c" "tamalib/hw.c"
                       INCLUDE_DIRS "." "tamalib"
                       PRIV_REQUIRES esp_driver_spi esp_driver_gpio esp_driver_ledc esp_timer esp_lcd)

# TamaLib 第三方源码: 放宽警告 (上游代码未按 -Werror 清理)
set_source_files_properties(
    "tamalib/tamalib.c" "tamalib/cpu.c" "tamalib/hw.c"
    PROPERTIES COMPILE_OPTIONS "-Wno-error;-Wno-unused-variable;-Wno-unused-but-set-variable;-Wno-sign-compare")
