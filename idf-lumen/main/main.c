/*
 * LUMEN on AlphaPi One S (核桃编程 / ESP32-S2)
 *
 * LUMEN 是 128x64 单色 OLED 界面框架（github.com/Xulijun180/LUMEN），
 * 这里把它移植到板载 160x128 ST7789 彩屏上，并把画布开到整屏：
 *   LUMEN 渲染 160x128 1bpp 帧缓冲 -> 转 RGB565 -> 逐页刷屏
 *   汉字由 GB2312 16x16 点阵字库补足（lm_text 自动走 UTF-8 分支）
 *
 * 按键：K1=上一个  K2=下一个  K3=确认  K4=返回
 *
 * 烧录提示：本板没有 BOOT 键。开机时按住 K1 会写强制下载位并复位，
 * 进入 ROM 下载模式，此时用 esptool（--before no-reset）即可重刷。
 */
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "nvs_flash.h"
#include "soc/rtc_cntl_reg.h"

#include "apps.h"
#include "lm_cjk.h"
#include "lm_ui.h"
#include "netmgr.h"
#include "port_lumen.h"
#include "sc7a20.h"
#include "st7789.h"
#include "weather.h"

static const char *TAG = "lumen_demo";

/* 界面字号切换：换字库 + 强制整屏重绘（行高由 LM_CJK_H 在绘制时动态计算） */
static void on_setting_change(void *ctx, int id, int32_t old_v, int32_t new_v)
{
    if (id != S_CJK || old_v == new_v) return;
    lm_ui_t *ui = (lm_ui_t *)ctx;
    lm_cjk_set_size((int)new_v);
    ui->force_full = true;
    ESP_LOGI(TAG, "UI font -> %d px", (int)new_v);
}

#define PIN_KEY1 10   /* K1 */

/* 按住 K1 开机 -> 强制进入 ROM 下载模式（一次性生效，复位后清除） */
static void download_mode_if_key1(void)
{
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << PIN_KEY1,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&io);
    vTaskDelay(pdMS_TO_TICKS(10));

    if (gpio_get_level(PIN_KEY1)) {
        ESP_LOGI(TAG, "K1 held -> ROM download mode");
        REG_WRITE(RTC_CNTL_OPTION1_REG, 1);
        esp_rom_software_reset_system();
    }
}

void app_main(void)
{
    download_mode_if_key1();

    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);

    st7789_init();
    port_init();

    /* 板载 SC7A20 加速度计；探测失败不影响 UI，传感器页会显示未连接 */
    if (sc7a20_init() != ESP_OK) {
        ESP_LOGW(TAG, "SC7A20 未就绪，传感器页将显示未连接");
    }

    /* 网络 + 天气：有凭据就后台回连，天气任务等联网后自己拉数据 */
    if (netmgr_init() == ESP_OK) {
        weather_init();
    } else {
        ESP_LOGW(TAG, "WiFi 初始化失败，天气站仅显示离线状态");
    }

    static lm_ui_t ui;
    lm_ui_init(&ui, port_get(), app_defaults, S_COUNT);

    /* 恢复上次选择的字号，并订阅后续切换 */
    lm_cjk_set_size((int)lm_get(&ui.settings, S_CJK));
    lm_subscribe(&ui.settings, on_setting_change, &ui);

    app_start(&ui);                 /* 开机动画 -> 主页 */

    ESP_LOGI(TAG, "LUMEN UI running");

    while (true) {
        netmgr_poll();              /* 连接超时/重试/配网收尾都在这里推进 */
        lm_ui_tick(&ui);
        vTaskDelay(pdMS_TO_TICKS(1));
    }
}
