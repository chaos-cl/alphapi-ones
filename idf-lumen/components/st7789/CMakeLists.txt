# ST7789 160x128 驱动（AlphaPi One S 板载屏）
idf_component_register(
    SRCS "st7789.c"
    INCLUDE_DIRS "include"
    REQUIRES driver
)
