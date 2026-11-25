"""AlphaPi One S 板载模块类型提示（仅供编辑器补全/静态检查）。

内容来自 2026-09-29 对本机板子 REPL 的 dir() 实测枚举，
板上运行的才是真实实现，本文件不参与烧录。
"""

# ---- hal: 硬件抽象层 ----------------------------------------------------
from machine import Pin, SoftI2C, UART

gpio_map: dict = {
    "tft_cs": 34, "tft_sck": 37, "tft_mosi": 38, "tft_dc": 36,
    "tft_miso": 45, "tft_rest": 35, "tft_bgl": 33,  # TFT 屏
    "buzzer": 21,                                    # 蜂鸣器
    1: 1, 2: 2,                                      # 边缘扩展脚 P1/P2
}
key_map: dict  # {1: Pin(13), 2: Pin(12), 3: Pin(11), 4: Pin(10)}, 0=按下
i2c_map: dict  # {"ACC": SoftI2C(scl=40, sda=39, freq=500000)}
uart_mcu: UART  # 与协处理器的 UART(460800), 方法: write/read/readline/readinto
