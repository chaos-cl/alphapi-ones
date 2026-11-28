#include "sc7a20.h"

#include "driver/i2c_master.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "sc7a20";

#define REG_WHO_AM_I 0x0F
#define REG_CTRL1    0x20
#define REG_CTRL2    0x21
#define REG_CTRL3    0x22
#define REG_CTRL4    0x23
#define REG_CTRL5    0x24
#define REG_OUT_X_L  0x28

#define I2C_TIMEOUT_MS 60

static i2c_master_bus_handle_t s_bus;
static i2c_master_dev_handle_t s_dev;
static bool    s_inited;
static bool    s_present;
static int16_t s_off[2];      /* X/Y 零点（水平校准） */

static esp_err_t wr(uint8_t reg, uint8_t val)
{
    uint8_t b[2] = { reg, val };
    return i2c_master_transmit(s_dev, b, sizeof(b), I2C_TIMEOUT_MS);
}

static esp_err_t rd(uint8_t reg, uint8_t *buf, size_t n)
{
    return i2c_master_transmit_receive(s_dev, &reg, 1, buf, n, I2C_TIMEOUT_MS);
}

esp_err_t sc7a20_init(void)
{
    if (s_inited) return s_present ? ESP_OK : ESP_ERR_NOT_FOUND;
    s_inited = true;

    i2c_master_bus_config_t bus_cfg = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = SC7A20_PIN_SDA,
        .scl_io_num = SC7A20_PIN_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    esp_err_t err = i2c_new_master_bus(&bus_cfg, &s_bus);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "i2c bus: %s", esp_err_to_name(err));
        return err;
    }

    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = SC7A20_ADDR,
        .scl_speed_hz = 400000,
    };
    err = i2c_master_bus_add_device(s_bus, &dev_cfg, &s_dev);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "add device: %s", esp_err_to_name(err));
        return err;
    }

    uint8_t who = 0;
    err = rd(REG_WHO_AM_I, &who, 1);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "WHO_AM_I 读取失败: %s（传感器可能未焊接/引脚变化）", esp_err_to_name(err));
        return err;
    }
    ESP_LOGI(TAG, "WHO_AM_I = 0x%02X", who);

    /* 100Hz，普通模式，XYZ 使能 */
    wr(REG_CTRL1, 0x57);
    /* 高分辨率 + BDU，±2g */
    wr(REG_CTRL4, 0x88);
    wr(REG_CTRL2, 0x00);
    wr(REG_CTRL5, 0x00);
    vTaskDelay(pdMS_TO_TICKS(20));

    s_present = true;
    s_off[0] = s_off[1] = 0;
    ESP_LOGI(TAG, "ready @0x%02X (SDA=%d SCL=%d)", SC7A20_ADDR, SC7A20_PIN_SDA, SC7A20_PIN_SCL);
    return ESP_OK;
}

bool sc7a20_present(void) { return s_present; }

esp_err_t sc7a20_read_mg(int16_t *x, int16_t *y, int16_t *z)
{
    if (!s_present) return ESP_ERR_INVALID_STATE;

    uint8_t b[6];
    esp_err_t err = rd(REG_OUT_X_L | 0x80, b, sizeof(b));   /* 自动递增位 */
    if (err != ESP_OK) return err;

    /* 12 位数据左对齐在 16 位里，右移 4 位即 mg（±2g，1mg/LSB） */
    int16_t rx = (int16_t)(((uint16_t)b[1] << 8) | b[0]) >> 4;
    int16_t ry = (int16_t)(((uint16_t)b[3] << 8) | b[2]) >> 4;
    int16_t rz = (int16_t)(((uint16_t)b[5] << 8) | b[4]) >> 4;

    if (x) *x = (int16_t)(rx - s_off[0]);
    if (y) *y = (int16_t)(ry - s_off[1]);
    if (z) *z = rz;
    return ESP_OK;
}

esp_err_t sc7a20_tare(void)
{
    if (!s_present) return ESP_ERR_INVALID_STATE;
    int16_t x, y, z;
    esp_err_t err = sc7a20_read_mg(&x, &y, &z);
    if (err != ESP_OK) return err;
    s_off[0] = (int16_t)(s_off[0] + x);
    s_off[1] = (int16_t)(s_off[1] + y);
    return ESP_OK;
}

void sc7a20_untare(void)
{
    s_off[0] = s_off[1] = 0;
}

/* ------------------------------------------------------------ 总线扫描 */
int sc7a20_scan(uint8_t *found, int max)
{
    if (!s_inited && sc7a20_init() != ESP_OK && !s_bus) {
        return -1;                 /* 总线都建不起来 */
    }
    if (!s_bus) return -1;

    int n = 0;
    for (uint8_t a = 0x08; a <= 0x77; a++) {
        if (i2c_master_probe(s_bus, a, 20) != ESP_OK) continue;
        if (found && n < max) found[n] = a;
        n++;
        ESP_LOGI(TAG, "I2C 应答 0x%02X", a);
    }
    ESP_LOGI(TAG, "I2C 扫描完成：%d 个设备", n);
    return n;
}
