# AlphaPi One S 板载 API 速查

> 以下内容全部来自对本机板子（2026-09-29 USB 直连）REPL 的实测枚举，
> 比网络上流传的老版 AlphaPi（量子兔 v1.0.3 之前）资料更新，两者硬件映射不同。

## 板子概况

| 项目 | 实测值 |
|---|---|
| 型号 | AlphaPi One S（核桃编程 / HETAO，USB VID 0x2F4E PID 0x0104） |
| 主控 | ESP32-S2 @ 240MHz |
| 固件 | MicroPython 1.19.1（737320dbc-dirty, 2024-01-31），IDF-V4.4.6 |
| 官方协议层 | `protocol` 模块自报 "Use HT protocol 240131 on OneS" |
| Flash | 8MB（`esp.flash_size()` = 8388608） |
| 屏幕 | ST7789 160×128 TFT（SPI2 @31.25MHz，rotation=1） |
| 加速度计 | SC7A20 三轴（I2C 地址 0x18，SDA=39，SCL=40） |
| 按键 | 4 个（GPIO 13/12/11/10，高电平有效：松开=0，按下=1） |
| 蜂鸣器 | `hal.gpio_map['buzzer']` = GPIO21，**实测板载无蜂鸣器**（PWM 驱动无声）——应为共享代码库的遗留定义 | hal.gpio_map + PWM 实测 |
| 麦克风 | 板载 SMD 麦克风（照片确认，丝印 S155），**录音数据通路已完全打通**: `record(槽位号)` → ESP32 文件系统生成数字命名文件（如 `3`），内容为 **8-bit 无符号 PCM, 22050Hz, 单声道, 变长**（最长 184320 字节 ≈ 8.36s）。底噪大（约 ±37/128），需 DSP：去直流 → 200Hz 高通 → 噪声门 → 归一化后 ASR 可用。可用 `ubinascii` base64 raw-REPL 快速拉取（17s/118KB）| REPL 实测 + Mac 回放确认人声 |
| 音效文件 | 板载 `*.dat` = **标准 WAV 文件**（RIFF/WAVE, PCM 22050Hz 8-bit 无符号 单声道），无专有编码；`playSound(名字)`/`playRecord(槽位)` 走协处理器播放 | 文件头解析 + Mac 播放验证 |
| 扬声器 | **板载无扬声器/蜂鸣器**，`playSound`/`playRecord` 协议正常但无声——音频输出应通过 P1/P2 外接配件模块 | 照片 + 听觉实测 |
| 红外接收 | 板载红外接收头（照片确认），`getIRKey()` 无参，无信号时返回 `'无'` | 照片 + REPL 实测 |
| P1/P2 扩展口 | 板底 2 个 3-pin 座（GVS: 信号/VCC/GND），信号脚 = **GPIO1(P1) / GPIO2(P2)**（hal.gpio_map 键 1/2）；教学 API 的 `LIGHT_1..8`/`TURN_ON`/`htow_write` 提示其承载核桃单总线配件协议；可用于外接有源蜂鸣器/喇叭模块（PWM 驱动）| hal.gpio_map + 产品发布报道（16 种扩展模块）|
| 协处理器 | 国产 MCU，UART 460800 连主控，负责音频播放/录音、提示音 |
| USB 串口 | `/dev/cu.usbmodemAlphaPi_ONES2`（115200，REPL 即此口） |
| 软件版本标记 | `testok` 文件：`SW_VER: 23112401 / HW_NAME: ONES | Nov 2` |

## 启动流程

```
boot.py      检查 testok 标记 → boot_key_detect()（按键检测）
init_ones.py 240MHz 主频 → 初始化 ST7789 (SPI2) → p.uart_write(0x0F,[1]) 协处理器握手
ht_main.py   p.init_files()（从 flash 0x160000 展开文件系统）→ p.check_hardware()
main.py      导入 forTeach231128 / patch_240108 → 番茄钟演示（25 分钟倒计时）
```

接 REPL 时 Ctrl+C 打断 main.py 即可；Ctrl+D 软复位会重新走完整启动流程。

## hal —— 硬件抽象层（推荐入口）

```python
import hal
hal.gpio_map   # {'tft_cs':34, 'tft_sck':37, 'tft_mosi':38, 'tft_dc':36,
               #  'tft_miso':45, 'tft_rest':35, 'tft_bgl':33,   # 背光
               #  'buzzer':21,  1:1, 2:2}                       # 边缘扩展脚 P1/P2
hal.key_map    # {1: Pin(13), 2: Pin(12), 3: Pin(11), 4: Pin(10)}   按下=1(高有效)
hal.i2c_map    # {'ACC': SoftI2C(scl=40, sda=39, freq=500000)}
hal.uart_mcu   # 与协处理器之间的 UART 对象 (write/read/readline/...)
```

## forTeach231128 —— 官方中文教学 API

`import forTeach231128 as t`（会自动完成屏幕与协处理器初始化；
`patch_240108`、`printChange231213` 与其共享同一命名空间）。

**显示（ST7789 160×128）**

```python
t.clear()                                        # 清屏
t.printPos(文本, 位置, 字号, 颜色)                  # 用法见官方 main.py:
#   位置: '上''下''左''右''中间''左上''左下''右上''右下'
#   字号: t.text_size 元素（'小''中''大'...，每级 16px）
#   颜色: t.font_colors_dict 键（'white''green''yellow'...）
t.printXy(x, y, 文本, ...)                        # 坐标打印
t.textzh / t.textzh_hard                         # 中文点阵绘制（HZK16/gb2312 字库）
t.readPic('tomato') / t.showPic(img, x?, y?)     # 读/显示板载 BMP（无扩展名）
t.showLine / t.scrollPic / t.ScreenSize / t.TFTColor
t.maker / t.makeb / t.makeg                      # 颜色合成
```

**传感器**

```python
t.getAttitude()    # 姿态/加速度（attitude_map）
t.shake_judge()    # 摇晃检测
t.isPressed()      # 按键（button_map / keyP）
t.getIR() / t.getIRKey()   # 红外遥控
```

**音频（协处理器, 经 uart_write/uart_read 协议帧 + calc_checksum）**

```python
t.playSound / t.playMusic / t.stopMusic
t.record / t.playRecord                    # 录音/回放
t.getVolume / t.setVolume / t.volumeUp / t.volumeDown
t.getSongName
```

**⚠️ 音频实测要点（拆机验证扬声器后修正）**:
- **扬声器存在且工作正常**: 黑色硬塑盒位于主板顶缘, 侧面**两个带格栅的出音口**,
  红黑双线经 2-pin JST 接功放; 外壳有对应的两个出音孔切口。
  （2026-10 用户换装魅族15 拆机扬声器, 兼容性良好, 音质更佳。）
- **`playSound(name)` 只认 4 个名字**: `right` / `wrong` / `tech` / `毕凡`
  （反汇编确认的映射表, 分别播 right.dat / wrong.dat / tech.dat / bifan.ima）。
  用其他名字**静默无操作**（不报错不发声）——这是"无声"之谜的根源之一。
- **音量刻度 0-255, 出厂默认 4（接近静音）**: `setVolume(9)` 听不见是正常的,
  测试务必 `setVolume(255)`。
- **`record(N)` / `playRecord(N)` 槽位必须是数字**（板面生成以数字命名的
  PCM 文件）; 传字符串会静默失败/屏幕报"录音编号错误"。
- **`p.play(文件, loop, ?)` 为底层接口（反汇编可见 playSound 调
  `p.play('right.dat', False, 5)`）。**
- **⚠️ 响度处理标准（用户标定, 所有板载音频必须经过）**:
  8-bit 音源动态范围有限, 生成/转换音频时必须走 +16dB 处理链——
  **峰值归一化 71% → ×6.3 增益 → tanh 软限幅 → 映射 8bit 域 ±126 居中 128**。
  经魅族15 拆机扬声器实测: RMS 15 → 62（+12dB 感知响度）, 无破音。
  已固化于 `tools/gen_weather_voice.py` 的 `to_wav8()`。

**扩展与杂项**

```python
t.LIGHT_1..8, t.TURN_ON / t.TURN_OFF       # 扩展灯组
t.SEGMENT_7 / t.SEGMENT_8                  # 数码管扩展
t.getGB2312 / t.q2b                        # 字库工具
t.clamp / t.sqrt / t.DataStruct / t.wait_time
t.device_id
```

## protocol —— 协议层（forTeach 的底层）

```python
import protocol as p
p.uart_write(cmd, bytearray) -> 收到的字节数    # 协处理器协议帧
p.GetAccelerationRaw()                         # 原始加速度
p.screen_init() / p.showBmp / p.showString     # 屏幕底层
p.play / p.rec                                 # 音频
p.init_files() / p.check_hardware()            # ht_main.py 调用的初始化
p.calc_checksum(...)
```

## ST7789 屏幕直驱（绕过教学层）

```python
from machine import Pin, SPI
import st7789, hal
spi = SPI(2, baudrate=31_250_000, polarity=0, phase=0,
          sck=Pin(hal.gpio_map['tft_sck']), mosi=Pin(hal.gpio_map['tft_mosi']),
          miso=Pin(hal.gpio_map['tft_miso']))
tft = st7789.ST7789(spi, 128, 160,
                    reset=Pin(hal.gpio_map['tft_rest'], Pin.OUT),
                    cs=Pin(hal.gpio_map['tft_cs'], Pin.OUT),
                    dc=Pin(hal.gpio_map['tft_dc'], Pin.OUT),
                    backlight=Pin(hal.gpio_map['tft_bgl'], Pin.OUT),
                    rotation=1)
tft.inversion_mode(False)
```

板上还有 `st7735_mpy`（ST7735 驱动）、`apa106`/`neopixel`（RGB 灯珠）、
`dht`/`ds18x20`/`onewire` 等通用驱动可用于外接传感器。

## UI 引擎与屏幕绘图（逆向成果）

**屏幕**: ST7789 160×128 横屏（native 128×160 竖屏 + MADCTL 0x60），出厂固件从不读屏（面板 SDA 无回读通路，RAMRD 实测返回全 0xFF，位拜/bit-bang 亦然）——**屏幕是电气只写的**。

**两条绘制管线**（用户肉眼标定结论）：
- ✅ **wrapper 原生管线**（颜色正确）: `t.tft.fillrect((x,y),(w,h),color565)`、
  `t.textzh_hard((x,y),文本,颜色565,字体,scale,True)`、`t.clear()`。
  颜色为标准 RGB565 整数（`fbui.rgb(r,g,b)`），与 `t.TFTColor(r,g,b)` 等价。
  文字走 HZK16 字库（charzh_hard 每字现开文件），ASCII 半宽 8px。
- ❌ **image() blit 管线**（颜色异常，勿用）: `t.tft.image(x0,y0,x1,y1,buf)`
  虽然驱动签名如此（反汇编 ST7735.mpy 确认），但自组 RGB565 缓冲 blit 后
  颜色错乱（成因在面板/驱动层，穷举字节序×BGR×反色×旋转 32 组合无一匹配）。

**fbui 引擎**（`assistant/fbui.py`）: wrapper 原生管线封装。API:
`rect/hline/card(圆角)/grad_v(分带渐变)/text/text_right/text_w/icon(行程像素画)`。
构造: `FB(t.tft, t.textzh_hard, t.sysfont_zh16)`。

**UI 预览**（免拍照迭代）: `make preview` —— 本地用同一份渲染函数 + 真实
HZK16/ASCII 字模 + Open-Meteo 实时数据渲染 PNG（`tools/preview_ui.py`），
管线已标定正确, 本地渲染 = 板子实际显示。板端 ASCII 字模表可从冻结模块
dump: `bytes(forTeach231128.ASCII_TABLE)`（95 字符 × 16 字节, 已存
`assistant/ascii_table.bin`）。

## C/C++ 逆向结论（ESP-IDF 开发所需参数）

**已逆向并实测验证**（`idf-mario/main/main.c` 即用这些参数实现并成功点亮屏幕）：

| 外设 | 参数 | 来源/验证 |
|---|---|---|
| ST7789 屏 | SPI2 31.25MHz mode0, SCK=37 MOSI=38 CS=34 DC=36 RST=35 背光=33, MADCTL=0x60 (rotation 1), INVOFF, 160×128 | 板载 `init_ones.py` 原文 + hal.gpio_map，烧录后实测点亮 |
| 加速度计 | SC7A20 @ I2C 0x18, SDA=39 SCL=40, CTRL_REG1=0x57, 读 OUT_X_L 需子地址 OR 0x80 | hal.i2c_map + REPL 自检实测 |
| 按键 K1-K4 | GPIO 10/11/12/13, 高电平有效（松开=0 按下=1） | hal.key_map + 自检实测 |
| 蜂鸣器 | GPIO21 | hal.gpio_map |
| 强制下载模式 | RTC_CNTL_OPTION1(0x3F408128) bit0=1 + 复位；ROM 输出 `boot:0x0 (DOWNLOAD)` | REPL 实测 + IDF `usb_console.c` 官方同款 |
| 芯片身份 | ESP32-S2R2, 内置 2MB PSRAM, 40MHz 晶振, MAC 80:65:99:41:C6:E0 | esptool 读 chip info |
| 协处理器音频 | UART 460800, 帧 = cmd + payload + calc_checksum, 握手 cmd 0x0F; 具体命令表未完全逆向 | init_ones.py 握手 + protocol 模块枚举 + vendor 仓库老版 .mpy 反汇编可继续挖 |
| USB 口真实架构 | **USB 座接的是协处理器的 USB-UART 桥**（描述符 HETAO/AlphaPi_ONES 固化在协处理器固件里，ESP32 固件全换后依然不变）；ESP32 的 USB OTG 引脚没有引到 USB 座。ROM 下载协议和出厂 REPL 都经过此桥；桥的 UART 侧引脚未确认（候选 43/44 或 8/9），demo 的应用层串口日志双路探测（`main.c` dual_uart_init）尚未在桥上出现 | 烧录/枚举行为综合实测推断 |

**未逆向**：协处理器 UART 的完整命令集（音频播放/录音/5×5LED 协议帧细节）、
`htow_write` 单总线扩展件协议。若需要，可反汇编 flash dump 里的 frozen 模块
（mpy 1.19.1 格式，用对应版本 mpy-tool）或抓 UART 波形比对 vendor 仓库反汇编文本。

## 透明文字渲染（fbui v2.2, 用户验收 ✓）

`textzh_hard` 系列会给每个字模画**黑色背景块**（字模缓冲含背景像素），
无法透出渐变/卡片背景。fbui v2.2 实现**真透明文字**：

- **字模来源**（板上现成资源）：
  - CJK: `t.getGB2312(字符)` → HZK16 文件偏移 → 读 32B（16 行 × 16bit, MSB=左）
  - ASCII: `forTeach231128.ASCII_TABLE`（每字符 16B, 8×16, 已 dump 至 assistant/ascii_table.bin）
- **绘制**: 逐行找笔画**游程（run）**→ 每次 `t.tft.fillrect((x,y),(run,1),颜色)`
  （行内游程合并, 一页 ~千次 fillrect, MicroPython 下 1-3s/页, 可接受）
- **效果**: 文字笔画外的背景完全透出（渐变/卡片/图标均可叠）, 点对点无放大。
- fbui.FB 构造: `fbui.FB(t.tft, gb=t.getGB2312, ascii_table=t.ASCII_TABLE, hzk_path="HZK16")`
- ⚠️ **出厂恢复会抹掉 qr.py/fbui.py 等自加模块**（文件系统整片回滚）,
  恢复出厂后必须重新上传: qr.py / fbui.py / 天气 main.py / tech.dat(语音)。


## 整机拆解（背面布局, 用户实拍分析）

- **供电**: 电池在独立下板上, 经**两颗螺丝柱压触供电**（与社区逆向记录一致:
  "通过螺丝柱供电这种方式确实第一次见"）; 主板上金色大垫圈 = 电源触点。
- **双 MCU 架构实锤**:
  - **ESP32-S2 主控**（背面右中灰色方片）+ SOP-8 SPI Flash（8MB, ESP32-S2
    无内置 flash）+ 40MHz 晶振 + 右边缘蛇形 PCB 天线（WiFi）;
  - **CH571F 协处理器**（左下, 沁恒 RISC-V BLE 5.3 MCU, 32MHz YXC 晶振）
    —— 即 uart_mcu@460800 的对端, 负责音频命令/红外/录音; 左边缘蛇形天线
    = BLE（主控固件未开放）。音频数据在协处理器手里, 主控拿不到原始音频流。
- **顶部大块黑色矩形** = 屏幕背衬泡棉（屏幕正后方防压/防漏光; 用户实测非电池）。
- **橙色 FPC（6S-FPC-FXD0180）+ 8pin 白色连接器** = 前面板互连（屏幕/麦克风/红外/按键）。
- **电源树**: USB-C → 充电 DC-DC（4R7 电感）→ 电池管理; 662K LDO ×3（3.3V 轨）、2R2 电感。
- **扬声器（拆机确认存在且工作）**: 黑色硬塑盒位于主板顶缘, 侧面**两个带格栅
  的出音口**（外壳有对应开孔）, 红黑双线经 2-pin JST 接功放, 由协处理器驱动。
  之前"无声"是 playSound 名字白名单 + 出厂音量 4/255 两个坑叠加, 非硬件问题。
- **P1/P2**: 背面右缘两个 3pin 排针; 另有 8pin 白色连接器（厂测/编程点）。
- **按键丝印映射**: A = key_map[1] = GPIO13（已实测确认）; B/C/D 依次推测为
  key_map[2..4] = GPIO12/11/10（高电平有效）。

## 本固件的坑（实测踩过）

1. **built-in `print()` 不上串口**：官方固件用 `printChange231213` 把 print
   重定向到 TFT 屏。要让电脑看到输出，用 `sys.stdout.write(...)`。
2. **`esp.flash_read(offset, buf)` 只收 bytearray**，不接受整型长度。
3. **加速度计多字节读要 OR 0x80**：SC7A20 属 LIS2DH 系，
   `i2c.readfrom_mem(0x18, 0x28 | 0x80, 6)` 才能连续读 XYZ（否则三轴同值）。
3. **raw REPL 应答格式非标准**：`OK + stdout + \x04\x04>`（标准格式是
   `stdout \x04 stderr \x04 OK`）。mpremote 兼容；自写脚本参考 `tools/dump_flash.py`。
4. **没有 `machine.bootloader()`**，esptool 无法经 USB-OTG 自动复位进下载模式；
   软件进下载模式用 `machine.mem32[0x3F408128] = 1` + `machine.reset()`（实测有效）。
5. 常规模式 REPL 下个别输出只回显命令不回显结果，用 mpremote 或 raw REPL 交互最稳。
6. **ESP32 复位后 USB 桥需要重新插拔**才恢复数据通路（桥在协处理器上, 见上表），
   这不是板子坏了。

## 备份与恢复

```bash
# flash 整片备份（只读, 已随环境搭建生成 firmware/alphapi_ones_factory_backup.bin）
.venv/bin/python tools/dump_flash.py firmware/my_backup.bin

# 板载文件系统备份（已导出到 board_fs/）
.venv/bin/mpremote connect /dev/cu.usbmodemAlphaPi_ONES2 fs cp :main.py board_fs/main.py

# 恢复文件（先 Ctrl+C 打断 main.py）
.venv/bin/mpremote connect /dev/cu.usbmodemAlphaPi_ONES2 fs cp board_fs/main.py :main.py

# 若将来刷坏固件, 用备份镜像整片恢复（需手动进入下载模式）
# .venv/bin/esptool --chip esp32s2 --port <PORT> --baud 460800 \
#   --before no_reset --after hard-reset write-flash 0x0 firmware/alphapi_ones_factory_backup.bin
```

## 参考资料

- 社区逆向仓库（老版 AlphaPi，GPIO/协处理器分析）：https://github.com/eggfly/AlphaPi
  - 拆解文章：https://blog.csdn.net/jd3096/article/details/127000637
- 官网（核桃编程，下载页）：http://lingxi.hetao101.com/alphapi
- 本仓库 `vendor/eggfly-AlphaPi/`：老版官方 rootfs v1.0.3、4MB flash 镜像、示例、.mpy 反汇编
- 本仓库 `board_fs/`：本机板子的完整文件系统导出（官方脚本 + 字库 + 音效 + 图片）
- MicroPython 官方文档（语法/标准库参考）：https://docs.micropython.org
