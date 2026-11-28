# AlphaPi One S STEM 开发板 —— MicroPython 开发环境

本目录是为 **核桃编程 AlphaPi One S**（USB 连接，ESP32-S2 主控，出厂即运行
MicroPython）搭建的本地开发环境。搭建时已通过网络检索 + 直接枚举板载固件
完成了全部资源收集，环境开箱即用。

## 板子速览

- **主控**：ESP32-S2 @ 240MHz，8MB Flash，MicroPython 1.19.1 定制固件（IDF-V4.4.6）
- **板载**：ST7789 160×128 彩屏、SC7A20 三轴加速度计、4×按键、蜂鸣器、红外接收、
  协处理器（负责音频播放/录音）
- **编程方式**：USB 虚拟串口即 REPL，MicroPython 直接写脚本即可，无需刷机
- **串口**：`/dev/cu.usbmodemAlphaPi_ONES2`（macOS）

## 目录结构

```
alphapi/
├── README.md            ← 本文件
├── Makefile             常用命令快捷方式 (make run / repl / tree / push)
├── requirements.txt     host 端依赖 (mpremote / esptool / rshell / pyserial)
├── .venv/               Python 虚拟环境（已装好依赖）
├── docs/
│   ├── API.md           板载 API 速查（hal / 教学 API / protocol / 已知坑）
│   └── PORTING-LUMEN.md LUMEN 移植笔记（1bpp→RGB565 / 中文点阵 / 配网 / 烧录链路 / 踩坑表）
├── examples/
│   ├── hello_alpha.py   环境自检：固件信息 + 按键 + 加速度计（跑通 = 环境就绪）
│   └── screen_demo.py   TFT 屏中文显示（官方教学 API）
├── tools/dump_flash.py  整片 flash 只读备份工具（已适配定制固件的非标 raw REPL）
├── board_fs/            板载文件系统完整导出（官方脚本 boot/main/init_ones/ht_main、
│                        字库 HZK16+gb2312、提示音 *.dat、图标 BMP、教学模块 *.mpy）
├── firmware/            alphapi_ones_factory_backup.bin（出厂固件 8MB 整片备份）
├── esp-idf/             ESP-IDF v5.4.2 框架（git 浅克隆, esp32s2 工具链已装）
├── idf-mario/           ESP-IDF 跳动马里奥 demo（C 语言裸机, 已烧录验证）
│   ├── main/main.c      ST7789 裸 SPI 驱动 + 帧缓冲 + 跳跃物理 + 下载模式钩子
│   ├── main/mario_assets.h  SMB 素材 RGB565 数组（tools/gen_assets.py 生成）
│   ├── assets/          素材原文件（github.com/reruns/mario 的 SMB 精灵图）
│   └── tools/flash_mario.py  一键烧录（借 REPL 进下载模式 → 烧录 → 复位）
├── idf-life/            LifeS2 生命游戏（Conway, 年龄着色 / 4 档速度 / 预置图案）
├── idf-wifimeter/       WiFiMeter 信号计（AP 列表 / 实时曲线 / 信道图）
├── idf-gotchi/          GotchiS2 电子宠物机（TamaLib 移植, 需自备 ROM）
├── idf-lumen/           LUMEN 多页面 UI 框架移植（当前主力固件）
│   ├── main/apps/       页面: 主页 / 时钟 / 天气 / 音乐 / 监控 / 传感器 / 设置 / 关于
│   ├── components/      lumen(框架) st7789(屏) sc7a20(加速度计) netmgr(配网) weather
│   ├── sim/             主机预览器: 同一套源码编到 PC 出图, 改 UI 不用烧板
│   ├── tools/           gen_cjk_font.py(点阵字库) flash.ps1(分块烧写+校验)
│   └── README.md        移植笔记: 1bpp→RGB565、中文点阵、配网、预览器 (另有 docs/PORTING-LUMEN.md)
├── vendor/eggfly-AlphaPi/   社区逆向仓库克隆（老版 AlphaPi：GPIO 分析、
│                        v1.0.3 官方 rootfs、示例、flash 镜像、mpy 反汇编）
```

## 快速上手

```bash
cd /Users/chaos/ZCodeProject/alphapi

make run                  # 在板上跑自检示例（串口回传固件信息/按键/加速度）
make repl                 # 进入交互式 REPL
make run FILE=examples/screen_demo.py    # 屏幕显示示例
make tree                 # 查看板子文件系统
make push F=你的脚本.py   # 上传到板子
make exec C='import hal; print(hal.gpio_map)'   # 任意语句
make preview              # 在 Mac 上渲染板子屏幕内容 (PNG, 免拍照迭代 UI)
```

## 板载固件集（全部可一键切换）

| 固件 | 工程 | 状态 |
|---|---|---|
| **LUMEN 多页面 UI**（当前主力） | `idf-lumen/`（C, LUMEN 框架移植） | ✅ 8 页 UI/中文点阵/天气站/传感器/手机配网 |
| **天气站 + 语音播报** | `assistant/weather_app.py` | ✅ 扫码配网/定位/7天预报/A键语音 |
| **GotchiS2 电子宠物机** | `idf-gotchi/`（C, TamaLib 移植） | ✅ 可玩, 无存档持久化 |
| **LifeS2 生命游戏** | `idf-life/`（C, Conway） | ✅ 年龄着色/4档速度/预置图案 |
| **WiFiMeter 信号计** | `idf-wifimeter/`（C, 零配置扫描） | ✅ AP列表/实时曲线/信道图 |
| 出厂 MicroPython | `firmware/`（8MB 整片备份） | ✅ 含番茄钟/语音助手可恢复 |

切换方式: MicroPython 应用 = mpremote 传 main.py + soft-reset;
C 固件 = idf.py build + 按住 A 拔插 + flash 脚本（各工程目录内有对应脚本）。

## 天气站（当前板上运行的应用）

**完全独立运行，无需 Mac**：开机 → 若无 `wifi.json` 则屏幕显示**扫码配网**
（手机扫二维码 → 自动连 `AlphaPi-Setup` 热点 → 弹出配网页输入家庭 WiFi）→
连网 → IP 定位（中文城市名，失败回落郑州）→ **7 天天气预报**
（Open-Meteo 免费 API，纯 HTTP 规避 mpy TLS 内存坑）。

- **A 键 = 语音播报**：婷婷 TTS 语音播报今明后三天天气（约 12 秒）
- **B/C/D 键 = 翻页**，翻到最后再按 = 刷新数据
- **语音更新**：Mac 上跑 `make voice` 重新生成最新预报语音（约 5 秒）
- 相关文件: `assistant/weather_app.py`（主程序）、`assistant/qr.py`（纯
  MicroPython 二维码编码器）、`assistant/fbui.py`（UI 引擎）、
  `tools/gen_weather_voice.py`（TTS 生成器）、`tools/preview_ui.py`（Mac 端像素级预览）

> ⚠️ **重要提醒**
> - 板子出厂 `main.py` 是官方演示程序（番茄钟），接 REPL 先 Ctrl+C 打断它；
>   Ctrl+D 软复位会重新运行官方程序。
> - 固件 `print()` 被官方重定向到 TFT 屏，电脑串口上看不到 print 输出，
>   调试时用 `sys.stdout.write(...)`（详见 docs/API.md「本固件的坑」）。
> - **刷任何自定义固件前务必保留 `firmware/alphapi_ones_factory_backup.bin`**，
>   这是本机板子的出厂镜像，刷砖后是唯一恢复手段。
> - 官方脚本有防呆：删除 `testok` 文件会导致 boot.py 抛异常拒绝启动。

## LUMEN 多页面 UI（`idf-lumen/`）

把 [LUMEN](https://github.com/Xulijun180/LUMEN)（为 128×64 单色 OLED 写的界面框架）
搬到这块 160×128 彩屏上，并把画布开到整屏：框架照旧渲染 **1bpp 帧缓冲**，刷屏时
按主题映射成 RGB565 双色（默认蒂凡尼蓝 `#0ABAB5` / 近黑 `#070B0F`）。

| 能力 | 说明 |
| --- | --- |
| 页面 | 启动动画 / 主页 / 时钟 / 天气 / 音乐 / 监控 / 传感器 / 设置 / 关于 |
| 中文 | GB2312 点阵 HZK16（默认）与 HZK12（紧凑），运行时切换并存 NVS |
| 天气站 | SoftAP 手机网页配网 → IP 定位 → Open-Meteo（当前 + 24h + 7 天） |
| 传感器 | 板载 SC7A20：水平仪 / 三轴读数 / 姿态角，三种视图 |
| 主机预览器 | `sim/` 把同一套源码编到 PC 出图，改 UI 不用烧板 |

<img src="idf-lumen/assets/weather-now.png" width="300" alt="天气页">
<img src="idf-lumen/assets/home.png" width="300" alt="主页">
<img src="idf-lumen/assets/sensor-level.png" width="300" alt="传感器">

```bash
cd idf-lumen && idf.py build        # 固件 1.5MB / 分区 3MB
# 按住 K1 插 USB 进下载模式，然后：
.\tools\flash.ps1 -Port COM6        # 分块烧写 + 回读校验
```

移植细节（1bpp→RGB565、RGB565 字节序的坑、字库、配网、预览器、烧录链路）见
**[docs/PORTING-LUMEN.md](docs/PORTING-LUMEN.md)**，日常用法见 `idf-lumen/README.md`。

已知限制：主控与协处理器（CH571F）之间的 UART 始终没打通，所以**音频 / 录音 / 红外
不可用**；探测过程与结论记在移植笔记第 8 节，相关诊断代码已从固件移除。

## ESP-IDF / 裸机开发（C 语言）

`idf-mario/` 是已验证的 C 工程模板（跳动马里奥 demo，已烧录运行）。日常工作流：

```bash
cd idf-mario
source ../.venv/bin/activate && source ../esp-idf/export.sh   # 每次 shell 需要
idf.py build                       # 编译 (首次会自动拉取 esp_tinyusb 组件)
../.venv/bin/python tools/flash_mario.py    # 烧录 (板子需在出厂 MicroPython 状态)
idf.py monitor                     # 看串口日志 (板子跑 demo 时 USB CDC 可能需拔插一次)
```

**烧录原理**（这台板子没有 BOOT 按键，全软件实现，详见 `tools/flash_mario.py` 注释）：
1. 经 MicroPython REPL 写 `RTC_CNTL_OPTION1` bit0=1 并 `machine.reset()` →
   ROM 忽略 strapping 直接进下载模式（此通路已多次实测）；
2. 刷了 demo 之后，进下载模式改由 **demo 自带的 K1 钩子**完成：
   按住 K1 重新上电，固件自己写强制位进下载模式（已实测）；
3. esptool 连接用 `--before no-reset`；若通过出厂 MicroPython 进入下载模式,
   需手动把传输块降到 0x800（持久化 USB 会话会让 esptool 认不出 OTG, 已踩坑）；
4. 烧完经 stub 清除强制位 + RTC 看门狗复位，直接进新固件。

**控制台/日志**：这块板的 USB 架构特殊——USB 描述符（HETAO/AlphaPi_ONES）在
ESP32 固件被完全替换后依然不变，说明 USB 口由**协处理器 MCU 的 USB-UART 桥**
提供，且其 UART 侧接在 ESP32 的哪组引脚上尚未确认（候选: UART0 43/44 或
uart_mcu 的 8/9）。demo 已实现双路 UART 460800 日志（见 main.c 的
`dual_uart_init`/`log2both`），但两者目前都未在桥上观察到输出；ROM 下载协议
和出厂 REPL 均可在此桥上工作（ROM 加载器会自动波特率适配）。**调试以屏幕
显示为准**（demo 本身就是可视化输出），串口日志待确认桥接引脚后可用。

**恢复出厂固件**：按住 K1 重新上电 → 下载模式 → 
`.venv/bin/esptool --chip esp32s2 --port <PORT> --before no-reset write-flash 0x0 firmware/alphapi_ones_factory_backup.bin`
（整片 8MB, 出厂镜像完整备份在手）。

**已知怪癖**：S2 的 TinyUSB CDC 在设备复位后 macOS 端会失联，拔插一次 USB 即恢复
（设备本身无恙）；这也是为什么 `idf.py monitor` 前可能要拔插。

## API 一览（详见 docs/API.md）

```python
import hal                       # 硬件抽象层
hal.key_map[1].value()           # 按键 K1 (0=按下)
hal.i2c_map['ACC']               # 加速度计 SoftI2C(SDA=39, SCL=40)
hal.gpio_map['buzzer']           # 蜂鸣器 = GPIO21

import forTeach231128 as t       # 官方中文教学 API（自动初始化屏幕/协处理器）
t.clear(); t.printPos('你好', '中间', '中', 'yellow')
t.getAttitude()                  # 姿态/加速度
t.playSound(); t.setVolume(80)   # 音频
t.showPic(t.readPic('tomato'))   # 显示板载图片
```

## 环境重建（换机/重置时）

```bash
python3 -m venv .venv
.venv/bin/pip install -r requirements.txt
```

## 资源来源

| 资源 | 来源 |
|---|---|
| 板子身份/固件版本 | 本机 USB 枚举 + REPL 实测（最权威） |
| 官方脚本与资源 | 板载文件系统导出 → `board_fs/` |
| 出厂固件备份 | REPL 分块读 flash → `firmware/` |
| GPIO/协处理器逆向分析 | [eggfly/AlphaPi](https://github.com/eggfly/AlphaPi)（老版参考） |
| 硬件拆解分析 | [CSDN: 量子兔alphapi硬件拆解](https://blog.csdn.net/jd3096/article/details/127000637) |
| 官方站点 | [lingxi.hetao101.com/alphapi](http://lingxi.hetao101.com/alphapi)（JS 下载页，资料少） |
| MicroPython 语法参考 | [docs.micropython.org](https://docs.micropython.org) |

注意：网络上（含社区仓库）的 AlphaPi 资料是**老版本**（4MB flash、5×5 LED 矩阵、
按键 A/B/C、加速度计在 I2C 6/7），与本机 One S（8MB、彩屏、4 按键、加速度计
I2C 39/40、蜂鸣器 GPIO21）硬件映射不同，写代码时以 docs/API.md 实测值为准。
