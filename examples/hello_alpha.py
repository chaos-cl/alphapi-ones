# Hello AlphaPi One S —— 开发环境自检脚本
# 运行: make run   (等价于 .venv/bin/mpremote connect <PORT> run examples/hello_alpha.py)
#
# 注意: 官方教学固件会把 built-in print() 重定向到 TFT 屏,
# 需要在电脑串口看到输出时用 sys.stdout.write()。
import sys
import time
import machine
import esp
import hal


def out(*args):
    sys.stdout.write(" ".join(str(a) for a in args) + "\r\n")


out("=== AlphaPi One S selftest ===")
out("cpu freq:", machine.freq(), "Hz")
out("flash:", esp.flash_size(), "bytes")
out("gpio_map:", hal.gpio_map)
out("key_map:", {k: str(v) for k, v in hal.key_map.items()})
out("i2c_map:", {k: str(v) for k, v in hal.i2c_map.items()})

# 按键状态: 高电平有效 —— 松开=0, 按下=1 (与社区逆向的老版一致)
KEY_GPIO = {1: 13, 2: 12, 3: 11, 4: 10}  # 实测 hal.key_map 的 GPIO 分配
keys = {k: machine.Pin(g, machine.Pin.IN).value() for k, g in KEY_GPIO.items()}
out("keys:", keys)

# 板载三轴加速度计 SC7A20 (I2C 地址 0x18, SDA=39, SCL=40)
# LIS2DH 系传感器: 多字节读必须置子地址最高位(0x80)开启地址自增
i2c = hal.i2c_map["ACC"]
i2c.writeto_mem(0x18, 0x20, b"\x57")  # CTRL_REG1: 使能 XYZ, 100Hz


def accel():
    raw = i2c.readfrom_mem(0x18, 0x28 | 0x80, 6)  # OUT_X_L..OUT_Z_H, auto-inc
    vals = []
    for i in range(3):
        v = (raw[2 * i] | (raw[2 * i + 1] << 8)) >> 4
        if v & 0x800:
            v -= 0x1000
        vals.append(v)
    return vals


for i in range(10):
    x, y, z = accel()
    out(f"accel[{i}] x={x} y={y} z={z}")
    time.sleep_ms(100)

out("=== selftest done ===")
