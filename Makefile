# AlphaPi One S 开发环境常用命令
# 板子通过 USB 连接, 串口为 /dev/cu.usbmodemAlphaPi_ONES2

PORT   ?= /dev/cu.usbmodemAlphaPi_ONES2
MPR    ?= .venv/bin/mpremote
FILE   ?= examples/hello_alpha.py

.PHONY: help repl run exec tree push remove backup-fs restore-fs reset

help:
	@echo "make repl        进入交互式 REPL (Ctrl+D 软复位会重跑官方 main.py)"
	@echo "make run         在板上运行示例 $(FILE) (不写入板子)"
	@echo "make push F=x.py 上传文件到板子根目录"
	@echo "make tree        列出板子文件系统"
	@echo "make exec C='...'  在板上执行语句, 如 make exec C='import hal; print(hal.gpio_map)'"

repl:
	$(MPR) connect $(PORT)

run:
	$(MPR) connect $(PORT) run $(FILE)

exec:
	$(MPR) connect $(PORT) exec "$(C)"

tree:
	$(MPR) connect $(PORT) fs tree

push:
	$(MPR) connect $(PORT) fs cp $(F) :$(notdir $(F))

remove:
	$(MPR) connect $(PORT) fs rm :$(F)

# 完整备份: flash 镜像与板载文件系统已在首次搭建时导出,
# 见 firmware/alphapi_ones_factory_backup.bin 与 board_fs/
backup-fs:
	mkdir -p board_fs
	$(MPR) connect $(PORT) fs cp -r :main.py :boot.py :ht_main.py :init_ones.py board_fs/

# ===== 语音助手 (小智平替: K1 说话 → Whisper 转写 → LLM → 屏幕显示) =====
# 1) 复制 assistant/config.example.json 为 assistant/config.json 并填入 API key
# 2) make assistant-install 安装板端应用到 main.py
# 3) make assistant-daemon 启动 Mac 端守护进程, 然后按 K1 说话

assistant-install:
	$(MPR) connect $(PORT) fs cp assistant/board_app.py :main.py
	$(MPR) connect $(PORT) soft-reset
	@echo "已安装。若串口无响应, 拔插一次 USB 后运行 make assistant-daemon"

assistant-daemon:
	.venv/bin/python assistant/daemon.py assistant/config.json

assistant-uninstall:   # 恢复出厂 main.py
	$(MPR) connect $(PORT) fs cp board_fs/main.py :main.py
	$(MPR) connect $(PORT) soft-reset

# UI 预览: 在 Mac 上用真实字模+真实数据渲染板子屏幕内容 (PNG), 免拍照迭代
preview:
	.venv/bin/python tools/preview_ui.py 郑州

preview-geo:
	.venv/bin/python tools/preview_ui.py 定位

# 语音播报: Mac TTS(婷婷) 生成天气语音 → 覆盖板上 tech.dat → 板上按 A 播放
voice:
	.venv/bin/python tools/gen_weather_voice.py 郑州

reset:
	$(MPR) connect $(PORT) soft-reset
