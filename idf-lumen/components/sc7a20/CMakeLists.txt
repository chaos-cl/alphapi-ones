# SC7A20 三轴加速度计（LIS2DH 兼容寄存器）
idf_component_register(
    SRCS "sc7a20.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_driver_i2c esp_driver_gpio
)
