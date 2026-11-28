# LUMEN UI Demo — AlphaPi One S

把 [LUMEN](https://github.com/Xulijun180/LUMEN)（128×64 单色 OLED 界面框架）移植到
AlphaPi One S（核桃编程 STEM 板，ESP32-S2 + ST7789 160×128 彩屏）上的多页面固件。

<p>
<img src="assets/home.png" width="250" alt="主页">
<img src="assets/weather-now.png" width="250" alt="天气">
<img src="assets/weather-24h.png" width="250" alt="24 小时">
</p>

> 以上全部是 `sim/` 主机预览器渲染出来的 PNG（同一套绘制代码、同一份字库），不是拍照。
> 配色是主题里的双色映射：蒂凡尼蓝 `#0ABAB5` / 近黑 `#070B0F`。

## 屏幕怎么适配的

LUMEN 原本是 **128×64、1bpp、SSD1306 page 格式**（1024 字节帧缓冲）。
本工程把画布直接开到板载 ST7789 的 **160×128**，界面按整屏排版：

```
LUMEN 渲染 160×128 1bpp（2560 字节，16 页）
        │  port_flush() 只收到「有变化的页」
        ▼
   每页 = 8 行 × 160 列，逐位展开成 RGB565（白 0xFFFF / 黑 0x0000）
        ▼
   st7789_blit() 贴到 (0, 0) —— 1:1 整屏，无缩放无边框
```

改动点只有三处：

- `core/lm_config.h`：`LM_W 160 / LM_H 128`（面板尺寸已可被 `lm_user_config.h` 覆盖）
- `main/port_lumen.c`：逐页整屏刷写，去掉原来的居中黑边
- 各页面 / `widget/lm_menu.c`：按 128px 高重排行距（菜单行高 20px、见 5 行）

## 中文显示

汉字用**专用点阵字库**，不是把大字号轮廓缩小——后者细笔画必然丢失，
表现为横画断裂、字糊成团（第一版就是这么踩的坑）。

两套字库，运行时可选：

| 字库 | 尺寸 | 字模来源 | 体积 | 用途 |
| --- | --- | --- | --- | --- |
| `cjk16.bin` | 16x16 | HZK16（UCDOS/WPS 时代的人工点阵） | 261 KB | 默认，最清晰 |
| `cjk12.bin` | 12x12 | HZK12 | 204 KB | 紧凑模式，一屏多 1~2 行 |

- 生成：`python tools/gen_cjk_font.py --hzk tools/fonts/HZK16 --cell 16 --out .../cjk16.bin`
  （换成 `--hzk tools/fonts/HZK12 --cell 12` 生成紧凑版；HZK 缺字时回退轮廓渲染）
- 链接：组件 CMake 用 `EMBED_FILES` 直接进 rodata，不占文件系统
- 渲染：`lm_text()` 按 UTF-8 逐字符分流——ASCII 交给 u8g2 原字体，
  汉字走 `core/lm_cjk.c` 查表后按行合成 span，因此**裁剪/偏移/XOR/抖动 alpha
  全部与拉丁文字共用同一条路径**，菜单、对话框、Toast、列表都自动支持中文
- 混排时拉丁字母按汉字行高自动垂直居中；`lm_text_w()` 按实际宽度算，居中/右对齐不会偏

**字号切换**：设置 → 显示设置 → 界面字号 → `清晰`(16) / `紧凑`(12)。
选项存进 NVS，重启保持。切换时 `lm_cjk_set_size()` 换字库并置 `force_full` 重绘；
菜单行高、标题栏、开关尺寸都由 `LM_CJK_H` 在绘制时动态计算，所以不用重建页面。

## 按键映射

| 板载键 | GPIO | LUMEN 逻辑键 |
| --- | --- | --- |
| K1 | 10 | PREV（上一个） |
| K2 | 11 | NEXT（下一个） |
| K3 | 12 | OK（确认，长按 = OK LONG） |
| K4 | 13 | BACK（返回，长按回主页；主页长按 = 息屏） |

按键为**高电平有效**，内部下拉兜底。4 键布局，页面代码与硬件无关。

## 目录结构

```
lumen_demo/
├── components/
│   ├── lumen/              # LUMEN 框架（core + widget + fonts + 精简 u8g2）
│   │   ├── core/           # 页面栈、动画、绘图、输入、设置
│   │   ├── widget/         # 菜单、控件、矢量图标
│   │   ├── fonts/          # 字体角色 + 6 个 u8g2 字体子集 + cjk16.bin
│   │   └── u8g2/csrc/      # u8g2 源码（仅字体渲染用）
│   ├── st7789/             # 板载 ST7789 驱动（SPI2 @31.25MHz + PWM 背光）
│   ├── sc7a20/             # SC7A20 三轴加速度计（I2C 0x18, SDA39/SCL40）
│   ├── netmgr/             # WiFi 连接 + 手机网页配网
│   └── weather/            # IP 定位 + Open-Meteo + 天气码映射
├── main/
│   ├── main.c              # 启动、NVS、主循环、K1 下载模式钩子
│   ├── port_lumen.c        # lm_port_t 实现：刷屏/按键/亮度/设置持久化
│   └── apps/               # LUMEN 官方示例页面（原样复用）
│       ├── app_boot.c      # 开机动画 "LUMEN"
│       ├── app_home.c      # 主页菜单
│       ├── app_clock.c     # 时钟
│       ├── app_weather.c   # 天气站（三视图 + 配网卡片）
│       ├── wx_icons.c      # 天气矢量图标
│       ├── app_music.c     # 播放器界面
│       ├── app_monitor.c   # 监控图表
│       ├── app_sensor.c    # 传感器：水平仪 / 三轴读数 / 姿态角
│       ├── app_settings.c  # 设置（亮度/字号/自动息屏/反色…）
│       └── app_about.c     # 关于
├── sim/                    # 主机预览器（把同一套代码编译到 PC 上出图）
│   ├── build_sim.ps1       # MSVC 编译（不依赖 vcvars/注册表）
│   ├── run_preview.ps1     # 一键渲染全部页面 + 拼总览图
│   ├── sim_main.c          # 场景驱动：按时间点 dump 帧缓冲
│   ├── host_port.c         # 内存屏幕 + 确定性时间 + 假设置
│   ├── stub_sc7a20.c       # 传感器假数据
│   ├── stub_net.c          # 网络 / 天气假数据
│   └── render.py           # PGM -> PNG（1:1 像素）
└── sdkconfig.defaults
```

## 主机预览器（改 UI 不用烧板）

`sim/` 把**同一套 core / widget / apps 源码**编译到 PC 上，用内存屏幕跑一遍，
按时间点把 160x128 的 1bpp 帧缓冲 dump 成图片。像素与真机完全一致——
同一套绘图代码、同一份字库、同样的行高计算。

```
cd idf-lumen
build_sim.ps1     首次编译（约 5 秒）
run_preview.ps1   渲染全部页面并拼总览图
```

产物：
- `sim/build/out/cjk16_*.pgm` / `cjk12_*.pgm` —— 每页按时间点截图（boot 取 4 帧）
- `sim/build/out/sheet.png` —— 全套总览
- `sim/build/out/big/*.png` —— 6 倍放大，看细节

单独渲一页 / 指定字号：
```
sim\build\sim_main.exe settings sim\build\out --cjk 12
```

原理：`lm_ui_step(ui, dt)` 是显式步进的接口，预览器用固定 1/60 秒推进，
所以动画是确定性的；`host_port.c` 只做三件事——把 `flush()` 收到的页拷进影子缓冲、
用假 RTC/设置、把按键交给 `lm_ui_post()` 注入。

注意：预览器的 settings 桩第一次必须**返回 false**（表示没有存档），让 `app_defaults`
生效。否则 `LM_S_MOTION=0` 会让所有弹簧动画停在初始帧，屏幕全黑——这是搭这套工具时
踩过的坑。

## 构建与烧录

```bash
# 环境：仓库根目录下的 esp-idf/ 即本机工具链
source ../esp-idf/export.sh          # Windows: ..\esp-idf\export.bat

cd idf-lumen
idf.py build                         # 固件约 1.5 MB / 分区 3 MB，余量 50%
```

### 进下载模式：按住 K1 再上电

这块板**没有 BOOT 键**，DTR/RTS 也没接到 ESP32（USB 口是协处理器 CH571F 的
UART 桥），所以 `esptool` 自己复位不了芯片。`main.c` 开头留了钩子：

```c
download_mode_if_key1();   // 按住 K1 上电 -> 写 RTC_CNTL_OPTION1=1 -> 软复位
```

**按住 K1 插上 USB**（或按住 K1 让板子复位），固件会把自己送进 ROM 下载模式，
屏幕保持全黑；此时 `esptool` 加 `--before no_reset` 即可连接。烧完由 esptool
复位芯片，新固件才会启动——**中途掉线的板子会停在下载模式，表现就是黑屏无响应**。

```bash
idf.py -p COM6 flash                 # 波特率固定 115200，见下
```

### 为什么另外还有一个分块烧写脚本

`tools/flash.ps1` 把 app 镜像切成 192 KB 一块，每块单独跑一次 `esptool`，
最后把整块区域读回来逐字节比对。在 `idf-lumen` 目录里执行 `.\tools\flash.ps1 -Port COM6`。

两个原因，都是实测踩出来的：

| 现象 | 原因 |
| --- | --- |
| 整包写到 30% 报 `Lost connection`，之后端口彻底失联 | CH571F 的桥扛不住 1.5 MB 连续传输 |
| 9 块全部报 “Hash of data verified”，板上却是旧固件 | 脚本在 `idf.py build` 还在写 `.bin` 时就读了文件，校验的是自己发出去的旧数据 |

所以脚本固定走「擦除 app 区 → 分块写 → 回读整个区域 → 与本地文件逐字节比较」，
只有全部相等才打印 `VERIFIED`。

## 移植到更高面板时的一个坑（已修）

LUMEN 原本只服务 8 页（64 行）的 OLED，`lm_port_t.flush()` 的脏页掩码是 `uint8_t`。
把 `LM_H` 改成 128（16 页）后，第 8~15 页的位被截断，**下半屏永远不刷新**——
表现为「只有上半屏有内容、下面全黑」。修复：把掩码改成 `uint16_t`
（`core/lm_ui.h`、`core/lm_ui.c` 的 `present()`、`main/port_lumen.c` 三处）。

## 烧录踩过的坑（都已验证）

1. **不要用 460800**：这块板的 USB 是协处理器 CDC 桥，波特率切换后会失联
   （`Unable to verify flash chip connection`），固定用 **115200**
2. **没有 BOOT 键**：靠固件里那个钩子（开机按住 K1）进下载模式，详见上一节
3. **烧完必须清 `RTC_CNTL_OPTION1`（0x3F408128）**：这一位在 RTC 域，不清的话
   每次复位都被拉回下载模式，屏幕就一直黑着（`flash.ps1` 已自动处理；手动清除：
   `python -m esptool --chip esp32s2 -p COM6 -b 115200 --before no_reset --after hard_reset write_mem 0x3F408128 0x0`）
4. **串口日志看不到是正常的**：ESP32 的 UART 没接到这个 USB 桥上，
   **一切以屏幕为准**
5. 真刷坏了：按住 K1 上电进下载模式，写回整片 8 MB 出厂备份
   `firmware/alphapi_ones_factory_backup.bin`（按仓库根 README 的说明获取）


## 传感器页

`app_sensor.c` 把板载 SC7A20 接进 UI，25Hz 采样 + 一阶低通：

| 视图 | 内容 | 操作 |
| --- | --- | --- |
| 水平仪 | 气泡随重力矢量移动，显示倾角，< 3° 提示「已水平」 | K3 把当前姿态设为水平 |
| 三轴读数 | X/Y/Z 的 mg 数值 + 以中心为零点的双向条 | K3 水平校准 |
| 姿态角 | 横滚 / 俯仰角 + 倾斜示意球 | — |

K1/K2 切换视图。摇晃（合加速度偏离 1g）时标题栏提示「摇晃」。
传感器探测失败不会影响 UI，页面会显示「未检测到 SC7A20」及 I2C 参数。

驱动在 `components/sc7a20/`：写 `CTRL_REG1=0x57`（100Hz/XYZ）、
`CTRL_REG4=0x88`（高分辨率 + BDU，±2g），读数时子地址 OR 0x80 连续读 6 字节，
右移 4 位得 mg。

## 天气站

基于同一套 UI 的联网天气页：**手机网页配网 + IP 自动定位 + Open-Meteo**。

### 数据链路

```
WiFi 连上
   └─ IP 定位：ip-api.com（中文城市名）→ 失败退 ipwho.is → 再失败用北京
        └─ Open-Meteo：current + hourly(24) + daily(7)，timezone=auto
             └─ cJSON 解析 → 快照（加锁拷贝）→ 天气页 10 分钟自动刷新
```

- **不硬编码城市**：按出口 IP 定位，显示定位到的城市名；换网络会自动换城市
- **不需要 API key**：Open-Meteo 免费，TLS 走 IDF 的证书 bundle
- **失败可恢复**：20 秒后自动重试；断网时页面显示网络状态而不是空白

### 三个视图（K1 / K2 翻页）

| 视图 | 内容 |
| --- | --- |
| 现在 | 大温度（数字滚动）+ 动画天气图标 + 体感 / 湿度 / 风力（蒲福风级） |
| 24 小时 | 温度折线（自适应量程）+ 降水概率柱 + 四个整点刻度 |
| 未来 4 天 | 天气图标、温度区间条、最低 / 最高 |

K3 = 立即刷新；长按 K3 = 开配网。天气图标（晴/多云/阴/雾/雨/雪/阵雨/雷）
全部用矢量绘制，`phase` 驱动太阳旋转、雨雪下落、雾带漂移。

### 手机网页配网

板子没有键盘，所以配网做成「热点 + 网页」：

1. 设置 → **无线网络**（或天气页长按 K3），板子开热点 **`LUMEN-XXXX`**（开放，无密码）
2. 手机连上该热点，浏览器打开 **`192.168.4.1`**
3. 页面自动列出周围 WiFi（含加密标识与信号强度），点选 SSID、输密码、连接
4. 凭据存 NVS，连上后板子 4 秒自动关热点，页面提示「已连接 + IP」

实现要点（`components/netmgr/`）：

- 扫描在独立任务里做（阻塞 1~3 秒），页面的 `/scan` 只读缓存，不卡 UI
- 配网用 **APSTA** 模式：热点开着的同时 STA 照常连接，连上后不用切模式重连
- 状态机由 `netmgr_poll()` 在 UI 帧循环推进（超时 15s、失败重试 4 次、间隔 4s）
- 网页是单块 rodata（`portal_html.h`），`/status` 每 1.5 秒轮询给手机看进度
- 重配网不会清掉旧凭据，连不上才需要重来；`POST /forget` 可清空

### 新增文件

```
components/
├── netmgr/                  # WiFi STA + SoftAP 配网（不依赖 LUMEN）
│   ├── netmgr.c
│   ├── portal_html.h        # 配网页面
│   └── include/netmgr.h
└── weather/                 # 定位 + Open-Meteo + WMO 码映射
    ├── weather.c            # HTTP、cJSON、后台任务、快照
    ├── weather_codes.c      # 纯查表（主机预览器共用）
    └── include/weather.h
main/apps/
├── app_weather.c            # 三视图 + 配网 overlay
└── wx_icons.c               # 天气矢量图标
sim/stub_net.c               # 主机预览器的假天气 / 假网络
```

### 分区表

WiFi + mbedTLS 证书 bundle 让固件从 774KB 涨到 **1.49MB**，原 1.5MB 单 app 分区放不下。
改用 `partitions.csv`（nvs 24K / phy 4K / factory **3MB**），8MB Flash 仍有 4.5MB 余量。
`idf.py build` 会自动重建分区表，烧录偏移不变（app 仍在 `0x10000`）。

### 预览器里的天气

`sim/stub_net.c` 提供一份固定的北京数据，所以不接板子也能看三个视图：

```
sim\build\sim_main.exe weather       sim\build\out   :: 现在
sim\build\sim_main.exe weather_hour  sim\build\out   :: 24 小时
sim\build\sim_main.exe weather_day   sim\build\out   :: 未来 4 天
sim\build\sim_main.exe portal        sim\build\out   :: 配网卡片
```

## 协处理器链路探测（已移除）

板载 CH571F 协处理器负责麦克风 / 红外 / 喇叭，主控与它之间有一条 UART。曾经为它
做过一整页诊断界面（I2C 扫描 / UART 抓帧 / 扫线 / 旁听），结论是**没打通**：

| 尝试 | 结果 |
| --- | --- |
| `hal.uart_mcu` 记录的 `UART(1, 460800, tx=3, rx=0)` | RX 恒 0，Tx 上数不到任何翻转 |
| 8 / 9（最早猜的一对） | 同上 |
| 43 / 44（UART0，esptool 烧写走的那条） | 同上 |
| 16 个候选脚**同时**听、每 500ms 补发握手 | 全部 0 翻转 |
| I2C 扫描 0x08–0x77 | 只有 `0x18`（SC7A20），协处理器不挂 I2C |

也就是说：这颗协处理器要么根本没在跑（出厂是 MicroPython，主控刷成自己的固件后
没有人去初始化它），要么它与主控的连线不在任何可达的 GPIO 上。继续试的成本已经
高于收益，于是把这一页从固件里删掉了：组件 `probe`、页面 `app_probe`、NVS 卡死
标记 `diag` 一并移除。

留下三条真金白银的经验：

1. **测量代码自己会制造假阴性。** 为了回读 Tx 电平调 `gpio_set_direction(INPUT_OUTPUT)`，
   而 IDF 的 `gpio_output_enable()` 第一句就是 `gpio_hal_matrix_out_default()`，源码
   注释写着 "No peripheral output signal routed to the pin, just as a simple GPIO
   output" —— 它**把外设信号从 pad 上摘掉**，改用谁都不写的 `GPIO.out` 驱动焊盘，
   于是「出脚 FAIL」是测出来的假象，连带后面所有握手帧都发到了空脚上。
   只想读引脚电平就用 `gpio_ll_input_enable()`，只写 IO_MUX 的 `FUN_IE`，一个输出位
   都不碰。
2. **高优先级任务会静默饿死 UI。** 装 UART 驱动那一版，`probe_task`（优先级 3）比
   `app_main`（优先级 1）高，它自旋时屏幕僵住、按键全无响应，还不 panic。改成
   「不装驱动、界面线程每帧直读硬件 FIFO」之后才干净。
3. **「全 0」必须有激励才有意义。** 被动听一条本来就安静的线，全 0 什么也证明不了。
   同时听多个脚 + 边听边发帧，才能把「我们没发」和「对端没回」分开。

真要重启这件事，第一步应该是接协处理器的调试口看它到底在不在跑，而不是继续在
ESP32 这边换引脚。

## 当前限制 / 下一步

- 天气数据 10 分钟刷新一次；暂无手动选城市（靠 IP 定位），出国/挂代理会定位到境外
- 配网热点是**开放**的（无密码），同一空间内别人也能连上填 WiFi；做产品时应加 PIN 或改为 WPA2
- `app_monitor` 仍是模拟数据；下一步可以把 CPU/内存换成真实 `esp_get_free_heap_size()` 等
- 蜂鸣器（GPIO21）、红外接收还没接进 UI
- 紧凑模式（12px）目前只把菜单/关于页的行高、控件尺寸跟着缩了；主页图标（34px）、
  时钟大字、传感器圆环仍按 16px 设计，切到 12px 时这些页面会显得"图大字小"。
  要彻底统一，需要把这些页面的几何量也乘上 `LM_CJK_H / 16`
- HZK12 只收录 6080 字模（覆盖到 GB2312 二级常用字），生僻字回退到轮廓渲染，
  笔画会比点阵细；HZK16 是全字集，默认模式不受影响
- 亮度设置已接到背光 PWM（LEDC），自动息屏/反色在设置页里可以直接验证
