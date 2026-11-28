# LUMEN → AlphaPi One S 移植笔记

把 [LUMEN](https://github.com/Xulijun180/LUMEN)（128×64 单色 OLED 的界面框架）搬到一块
160×128 彩屏的 ESP32-S2 开发板上，并在这套 UI 上陆陆续续加进了时钟、天气站、传感器、
WiFi 配网。这份文档记录**怎么做的**和**踩过哪些坑**——后者往往比前者有用。

- 目标板：**AlphaPi One S**（核桃编程 STEM 板）
- 框架：ESP-IDF v5.5.6 LTS，目标 `esp32s2`
- 工程：[`idf-lumen`](../idf-lumen)

---

## 1. 硬件清点

| 部件 | 型号 / 参数 | 备注 |
| --- | --- | --- |
| 主控 | ESP32-S2 @240MHz，8MB Flash，2MB PSRAM | S2 自带的 USB OTG 本板未用，USB 走协处理器桥 |
| 屏幕 | ST7789 **160×128** IPS，SPI | SCK 37 / MOSI 38 / CS 34 / DC 36 / RST 35 / BLK 33 |
| 按键 | K1–K4 = GPIO **10/11/12/13** | **高电平有效**（按下为 1），内部下拉兜底 |
| 加速度计 | SC7A20，I2C 地址 `0x18` | SDA 39 / SCL 40 |
| 蜂鸣器 | GPIO21 | 板载未焊，代码保留 |
| 协处理器 | CH571F（RISC-V + BLE） | 麦克风 / 红外 / 喇叭；链路**未打通**，见第 8 节 |
| USB | 协处理器的 USB-UART 桥（`VID_2F4E`） | 不是 ESP32 原生 USB，也不是 CH340 |

屏幕 SPI 跑 **31.25MHz**、mode 0、`MADCTL=0x60`（rotation=1）、无反色。这组参数直接沿用
原厂 `idf-mario` demo 里实测通过的值，省掉了自己摸时序的时间。

---

## 2. 移植路线：为什么不是"裁成 128×64"

最省事的做法是把 160×128 的屏中间挖一块 128×64 出来，UI 一行代码不改。但那样四周
留黑边，一块好屏浪费一半。所以选择**把画布直接开到整屏**：

```
LUMEN 渲染 160×128 1bpp 帧缓冲（2560 字节 = 16 页 × 160 列）
        │  present() 按页算 FNV 哈希，只把"变了的页"交给 port_flush()
        ▼
   1bpp → RGB565（亮 = 主题色，灭 = 背景色）
        ▼
   st7789_blit() 贴到 (0,0)，1:1，无缩放
```

改动只有三处：

1. `components/lumen/core/lm_config.h`：`LM_W 160 / LM_H 128`（可由 `lm_user_config.h` 覆盖）
2. `main/port_lumen.c`：逐页整屏刷写，去掉原来的居中黑边逻辑
3. 各页面 / `widget/lm_menu.c`：按 128px 高重排行距

**代价**：所有页面的几何量都得重新排一遍。这块工作量比想象中大——LUMEN 原本按 128×64
设计，菜单行高 12px、一屏 4 行；放到 128px 高以后行高 20px、一屏 5 行才不至于空得发慌。
主页图标也从 24px 放大到 33–34px。

---

## 3. 屏幕层

### 3.1 1bpp → RGB565

`port_flush()` 拿到的是"这一页的 160 列 × 8 行的位图"。逐行取位，展成 `uint16_t`：

```c
dst[x] = ((src[x] >> y) & 0x01) ? COL_FG : COL_BG;
```

- `COL_FG` = 主题色（蒂凡尼蓝 `#0ABAB5`），`COL_BG` = `#070B0F`
- 编译期 `LUMEN_THEME` 可切回纯黑白（`THEME_MONO`）
- 所以"换配色"不需要动任何 UI 代码，只改这两个常量

### 3.2 增量刷屏

LUMEN 每帧全量重绘（软件渲染，无脏矩形），但 `present()` 会按页做 FNV 哈希，只把内容
变化的页交下来。对 160×128 来说一页 = 160×8 像素，最坏情况整屏 16 页 = 2560 像素列，
SPI 上约 2.5ms 一帧，跑 60fps 没压力。

### 3.3 【坑】RGB565 字节序：黑白的对称性把 bug 藏了整整一周

ST7789 要求**高字节先发**（MSB first）。ESP32 是小端，把 `uint16_t` 直接丢进
`spi_transaction_t` 发出去，字节序是反的。

问题在于：`0x0000`（黑）反了还是黑，`0xFFFF`（白）反了还是白。**纯黑白主题下这个 bug
完全不可见**，一切都"正常"。直到某天把主题改成蒂凡尼蓝 `0x0AF5`（反了是 `0xF50A`，
一种橙红），屏幕依然是黑白——这才暴露。

修法是在驱动层做一次翻转，且**只翻一次**：

```c
static inline uint16_t be16(uint16_t c) { return (uint16_t)((c << 8) | (c >> 8)); }
/* blit: 逐行进 row_buf 翻转后发；fill_rect: 先把常量翻转一次 */
```

> 教训：单色主题是字节序 bug 的最佳伪装。换彩色之前，永远不要相信"黑白显示正常"。

### 3.4 背光

`LEDC` PWM 驱动 GPIO33，`st7789_backlight(percent)` 接设置页的亮度选项（10%–100%）。
初始化结束时先给最亮，避免"屏幕黑了以为没起来"。

---

## 4. 中文显示

### 4.1 为什么不用"缩小大字号"

第一版把 24px 的轮廓字体用 u8g2 缩到 16px，结果横画断裂、竖画粘连，整屏糊成一团。
汉字在 16px 这个尺寸上**必须用人工点阵**：笔画位置是设计出来的，不是算出来的。

### 4.2 两套点阵字库

| 字库 | 尺寸 | 来源 | 体积 | 用途 |
| --- | --- | --- | --- | --- |
| `cjk16.bin` | 16×16 | HZK16（UCDOS/WPS 时代） | 261 KB | 默认，最清晰 |
| `cjk12.bin` | 12×12 | HZK12 | 204 KB | 紧凑模式，一屏多 1–2 行 |

- 生成：`python tools/gen_cjk_font.py --hzk tools/fonts/HZK16 --cell 16 --out .../cjk16.bin`
- 打包：组件 CMake 用 `EMBED_FILES` 直接进 rodata，不依赖文件系统
- 查表：GB2312 区位码 → 字模偏移，缺字时回退到轮廓渲染

### 4.3 与拉丁文字共用同一条绘制路径

这是整个中文支持里最关键的设计决定。`lm_text()` 按 UTF-8 逐字符分流：

- ASCII → 原来的 u8g2 字体
- 汉字 → `core/lm_cjk.c` 查表，按行合成 span

于是**裁剪、偏移、XOR、抖动 alpha、反色**这些绘制语义全部自动继承，菜单、对话框、
Toast、列表一个都不用改就能显示中文。混排时拉丁字母按汉字行高自动垂直居中；
`lm_text_w()` 按实际宽度计算，居中/右对齐不会偏。

### 4.4 运行时切换字号

设置 → 显示设置 → 界面字号 → `清晰`(16) / `紧凑`(12)，选项存 NVS。

切换时 `lm_cjk_set_size()` 换字库并置 `ui->force_full = true` 强制整屏重绘。**菜单行高、
标题栏、开关尺寸都是绘制时按 `LM_CJK_H` 动态算的**，所以不需要重建页面对象。

---

## 5. 输入与 UI 适配

| 板载键 | GPIO | LUMEN 逻辑键 |
| --- | --- | --- |
| K1 | 10 | PREV（上一个） |
| K2 | 11 | NEXT（下一个） |
| K3 | 12 | OK（确认；长按 = OK LONG） |
| K4 | 13 | BACK（返回；长按回主页；主页长按 = 息屏） |

按键是**高电平有效**，`port_lumen.c` 里做 15ms 去抖 + 边沿检测，再翻译成 LUMEN 的
`lm_event_t`。页面代码完全不碰 GPIO，所以主机预览器里可以用假按键驱动同一套页面。

重排过的几何量（16px 字号下）：

- 菜单行高 20px，一屏 5 行
- 主页 7 项：图标 33px、`SPACING 44`
- 设置页 6 项（删掉硬件诊断后）
- 关于页 LOGO 上移到 y=7

---

## 6. 天气站

### 6.1 组件划分

| 组件 | 职责 |
| --- | --- |
| `netmgr` | WiFi 状态机（IDLE/TRYING/ONLINE/FAILED）、凭据 NVS、SoftAP + httpd 配网 |
| `weather` | IP 定位 → Open-Meteo 拉数据 → WMO 码映射；10 分钟刷新，快照加锁拷贝 |

`netmgr_poll()` 挂在主循环里，**没有独立任务**——所有重试、超时、配网收尾都在
`app_main` 的循环里推进，避免再出现"高优先级任务饿死 UI"这种事（第 8 节）。

### 6.2 手机网页配网

- ESP32 开热点 `LUMEN-XXXX`（开放，无密码）+ `httpd` @ `192.168.4.1`
- 手机上填 SSID / 密码，POST 到 `/save`，设备侧 `url_decode` 后用 `esp_wifi_set_config`
  存 NVS 并尝试连接
- `/status` 返回 `st / ip / ssid / portal / r / ch / ce`，网页上显示连接进度
- 连不上时**把错误码和信道一起显示出来**，这比"连接失败，请检查密码"有用一百倍

### 6.3 定位与数据

- 定位：`ip-api.com` 主、`ipwho.is` 备（都支持 HTTPS-free 的明文 JSON，省 TLS 开销）
- 天气：Open-Meteo `current + hourly24 + daily7`，`timezone=auto`
- 刷新：10 分钟一次；数据快照加互斥锁整体拷贝，避免 UI 读到半截
- 展示：蒲福风级、WMO 天气码 → 9 种手绘矢量图标（下落区间跟图标尺寸走，否则雨线会
  掉到屏幕外撞到圆点上）

### 6.4 【坑】固件撑爆分区

加 WiFi + mbedTLS 证书 bundle 后固件从 774KB 涨到 **1.49MB**，原 1.5MB 单 app 分区放不下
（`factory` 分区还要留 bootloader 之外的空间）。

解决：自定义 `partitions.csv`，`factory` 给 **3MB**：

```
nvs,      data, nvs,     0x9000,   0x6000,
phy_init, data, phy,     0xf000,   0x1000,
factory,  app,  factory, 0x10000,  0x300000,
```

同时必须删掉 `sdkconfig.defaults` 里的 `CONFIG_PARTITION_TABLE_SINGLE_APP_LARGE=y`
（它和自定义分区表冲突）。烧录偏移不变，app 仍在 `0x10000`。

---

## 7. 主机预览器：不用烧板也能改 UI

这块板**串口日志基本读不到**（USB 是协处理器的桥，ESP32 侧 UART 引脚未确认），调试只能
靠屏幕。于是做了一个主机预览器：

```
sim/build_sim.ps1   MSVC 编译（不依赖 vcvars / 注册表）
sim/sim_main.exe <场景> <输出目录>
sim/render.py        PGM → PNG（按主题色上色，1:1 像素）
```

核心思路：**同一套 core / widget / apps 源码**，只把平台层换掉。

- `sim/host_port.c`：内存屏幕 + 确定性时间 + 假设置存储
- `sim/stub_sc7a20.c`、`sim/stub_net.c`：传感器/网络固定假数据
- `sim_main.c`：按场景名把某个页面推到栈上，在指定时间点 dump 帧缓冲

好处不只是"看着方便"：**像素与真机完全一致**（同一份渲染代码），排版重叠、越界、
中文挤在一起这类问题在 PC 上就能发现。这份工程里所有版式问题都是先在这里看出来再去烧板的。

> 副产品：`render.py --fg/--bg` 可以模拟任意主题色。RGB565 字节序那个 bug 就是靠它
> 对比"预览器是蓝的、真机是黑的"才定位到的。

---

## 8. 协处理器链路探测（已放弃，功能已从固件移除）

板载 CH571F 负责麦克风 / 红外 / 喇叭，主控与它之间有一条 UART。出厂 MicroPython 固件里
写的是 `hal.uart_mcu = UART(1, 460800, tx=3, rx=0)`。为此做过一整页诊断界面，结论是
**没打通**：

| 尝试 | 结果 |
| --- | --- |
| `UART(1, 460800, tx=3, rx=0)` | RX 恒 0，Tx 上数不到任何翻转 |
| 8 / 9（最早猜的一对） | 同上 |
| 43 / 44（UART0，esptool 烧写走的那条） | 同上 |
| 16 个候选脚**同时**听 + 每 500ms 补发握手 | 全部 0 翻转 |
| I2C 扫描 `0x08–0x77` | 只有 `0x18`（SC7A20），协处理器不挂 I2C |

结论：这颗协处理器要么根本没在跑（主控刷成自己的固件后没人初始化它），要么连线不在
任何可达 GPIO 上。继续试的成本高于收益，于是把组件 `probe`、页面 `app_probe`、NVS
卡死标记 `diag` 全部删掉。

留下的三条经验：

1. **测量代码会制造假阴性。** 为了回读 Tx 电平调 `gpio_set_direction(INPUT_OUTPUT)`，
   而 IDF 的 `gpio_output_enable()` 第一句是 `gpio_hal_matrix_out_default()`——它
   **把外设信号从 pad 上摘掉**，改用谁都不写的 `GPIO.out` 驱动焊盘，焊盘恒 0。
   于是"出脚 FAIL"是自己的测量手段造成的；更糟的是这个自检跑在 `probe_init()` 里，
   导致之后所有握手帧都发到了空脚上，"16 脚全静"是在**线上一片真空**时测的。
   只想读电平就用 `gpio_ll_input_enable()`（只写 IO_MUX 的 `FUN_IE`）。
2. **高优先级任务会静默饿死 UI。** 装 UART 驱动那一版，`probe_task`（优先级 3）高于
   `app_main`（1），自旋时屏幕僵住、按键全无响应，还不 panic。改成"不装驱动、界面
   线程每帧直读硬件 FIFO"才干净。
3. **"全 0" 必须有激励才有意义。** 被动听一条本来就安静的线，全 0 什么也证明不了。

---

## 9. 构建与烧录

### 9.1 编译

```bash
source ../esp-idf/export.sh      # Windows: ..\esp-idf\export.bat
cd idf-lumen
idf.py build
```

固件约 **1.5MB**，3MB 分区还剩一半。

### 9.2 烧录：这块板有三件事和别的板子不一样

在 `idf-lumen/` 目录下跑 `.\tools\flash.ps1 -Port COM6`（或 `idf.py -p COM6 flash`）。

**① 必须分块写。** 这颗 USB-UART 桥承受不了 1.5MB 连续传输，写到 30% 左右必然
`Lost connection`，之后端口直接变哑巴。`flash.ps1` 把镜像切成 192KB 一块，每块单独跑一次
esptool，失败只重做那一块。

**② 写完必须回读校验。** 曾经出现过"9 块全部 `Hash of data verified`，但板上跑的还是
上一个镜像"——因为脚本在 `idf.py build` 还没写完 `.bin` 时就把文件读进内存了，校验的是
它自己发出去的旧数据。现在最后一步会把整个 app 区读回来跟本地文件逐字节比对，只有全等
才打印 `VERIFIED`。

**③ 烧完芯片停在下载模式，必须拔插 USB。** 这块板的 DTR/RTS 复位不通，esptool 的
`--after hard_reset` 等于没做。**屏幕全黑、按键无响应、串口 0 字节**就是这个状态。
判据：`esptool --before no_reset chip_id` 能连上 = 芯片还在 ROM 里。

### 9.3 强制下载模式（没有 BOOT 键）

开机时**按住 K1**，`main.c` 会写 `RTC_CNTL_OPTION1` 的强制下载位再软复位：

```c
if (gpio_get_level(PIN_KEY1)) {
    REG_WRITE(RTC_CNTL_OPTION1_REG, 1);   /* 0x3F408128 bit0 */
    esp_rom_software_reset_system();
}
```

这个位**一次性有效**，正常启动一次后会自动清掉。如果哪天板子"永远进下载模式"，在
esptool 里 `write_mem 0x3F408128 0x0` 清一下即可。

### 9.4 刷机前先备份整片 Flash

出厂固件（含协处理器配置、字体、示例）在 `firmware/` 下有一份 8MB
整片备份。刷任何东西之前先 `esptool read_flash 0 0x800000` 存一份，这是唯一的后悔药。

---

## 10. 踩坑总表

| 分类 | 现象 | 真因 | 修法 |
| --- | --- | --- | --- |
| 屏幕 | 换彩色主题后仍是黑白 | `st7789_blit` 没做 RGB565 字节序翻转；黑白对称看不出来 | 逐行 `be16()` 后发送 |
| 屏幕 | 反色块上的文字糊成噪点 | 反色前没设 alpha | `lm_gfx_alpha(g, 1)` |
| 字库 | 汉字笔画断、糊成团 | 用轮廓字体缩小 | 换 HZK16/HZK12 点阵 |
| 字库 | 两行中文叠在一起 | 中文字形 16px 高，行距按 14px 排 | 行距 ≥ 20px |
| 字库 | 宏重名告警 | `ST7789_H` / `LM_CJK_H` 与屏高、字高宏撞名 | 加尾下划线 |
| UI | 雨线掉出图标边界 | 下落区间用固定 15px | `span = max(7, w * 0.85)` |
| 构建 | `-Werror=stringop-truncation` | `strncpy` 到定长 SSID | `copy_str()`：`memcpy` + 手动 NUL |
| 构建 | 固件超分区 | WiFi + TLS 让固件到 1.49MB | 自定义 3MB 分区表 |
| 网络 | 输对密码仍提示"密码错" | 四处 WiFi 层缺陷叠加（见下） | 逐条修 |
| 网络 | 提示"没找到这个网络" | **`url_decode()` 不在 `&` 处停**，SSID 被吃成 `MyHome-2.4G&pass=...` | 加 `&` 截断 + NVS 脏数据检测 |
| 烧录 | 每块都校验通过但跑的是旧镜像 | 脚本在 build 写完 bin 之前读了文件 | 回读整区逐字节比对 |
| 烧录 | 黑屏 + 按键全无响应 | 芯片停在 ROM 下载模式（DTR/RTS 不通，`--after hard_reset` 无效） | 拔插 USB；或清 `RTC_CNTL_OPTION1` 后复位 |
| 烧录 | esptool 打开端口就把 S2 按进下载模式 | 桥的 DTR/RTS 行为异常 | `--after no_reset` + 拔插 |
| 诊断 | 「出脚 0 / 全静」 | 自检代码自己摘掉了 UART 的 pad 路由（见第 8 节） | `gpio_ll_input_enable()`，别碰输出使能 |

配网那四处的细节（都是真隐患，只是不是最终病因）：

1. `esp_wifi_disconnect()` 是异步的，紧接着 `set_config + connect` 会失败 → 必须分帧
   （`apply_stage=1`，下一帧再连）
2. 国家码默认只认信道 1–11，路由器在 12/13 上永远扫不到 →
   `esp_wifi_set_country({"CN", 1, 13, 20, MANUAL})`
3. `WIFI_REASON_ASSOC_LEAVE`（8）是**主动断开**，不能当认证失败
4. SoftAP 固定 ch1，某些手机的 5GHz 优先策略会连不上 → 配网页面写明"请连 2.4G"

> 最有价值的一条方法论：**先看 `reason` 码再动手**。`201` 是"找不到 SSID"，`15/202` 是
> "密码/握手失败"，两者方向完全相反。一开始只笼统显示"连接失败"，于是在密码上折腾了
> 两轮，而真正的 bug 在 URL 解码。

---

## 11. 已知限制

- 天气 10 分钟刷新一次，无手动选城市（靠 IP 定位），挂代理会定位到境外
- 配网热点是**开放**的，同一空间内别人也能连上来填 WiFi；做产品应加 PIN 或 WPA2
- `app_monitor` 仍是模拟数据，可换成真实的 `esp_get_free_heap_size()` 等
- 紧凑模式（12px）只缩了菜单/关于页的行高与控件；主页图标、时钟大字、传感器圆环仍按
  16px 设计，切过去会"图大字小"
- HZK12 只收 6080 字模（GB2312 二级常用字），生僻字回退轮廓渲染
- 音频/红外走协处理器，链路未打通，相关功能未接入 UI

---

## 12. 目录速查

```
idf-lumen/
├── components/
│   ├── lumen/        LUMEN 框架（core 页面栈/动画/绘图，widget 菜单，fonts 字体，精简 u8g2）
│   ├── st7789/       ST7789 160×128 驱动（SPI2 @31.25MHz + LEDC 背光）
│   ├── sc7a20/       SC7A20 加速度计
│   ├── netmgr/       WiFi 状态机 + SoftAP 手机网页配网
│   └── weather/      IP 定位 + Open-Meteo + WMO 码表
├── main/
│   ├── main.c        启动、NVS、主循环、K1 下载模式钩子
│   ├── port_lumen.c  lm_port_t 实现：刷屏 / 按键 / 亮度 / 设置持久化
│   └── apps/         页面：boot / home / clock / weather / music / monitor / sensor / settings / about
├── sim/              主机预览器（同一套源码编到 PC 出图）
├── tools/
│   ├── gen_cjk_font.py   HZK16/HZK12 点阵 -> cjk16.bin / cjk12.bin（fonts/ 与 tools/fonts/）
│   └── flash.ps1         分块烧写 + 回读逐字节校验
└── sdkconfig.defaults
```
