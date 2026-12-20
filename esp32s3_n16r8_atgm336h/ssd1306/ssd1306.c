/**
 * @file ssd1306.c
 * @brief SSD1306 128x64 OLED 驱动实现（帧缓存 + 页面级增量刷新 + 统一字库）
 */
#include "ssd1306.h"
#include "oled_font.h"

#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "SSD1306";

static i2c_master_dev_handle_t s_dev = NULL;
static SemaphoreHandle_t s_lock = NULL;
static uint8_t s_addr = 0x3C;

/* 帧缓存 + 屏上实际内容的影子副本，用于页面级差分 */
static uint8_t s_fb[SSD1306_PAGES][SSD1306_WIDTH];
static uint8_t s_shadow[SSD1306_PAGES][SSD1306_WIDTH];
static bool    s_on = true;
static bool    s_inited = false;

/* 发送缓冲：1 字节控制字 + 128 字节数据，只在持锁时使用 */
static uint8_t s_tx[SSD1306_WIDTH + 1];

/* ------------------------------------------------------------------ */
/* 底层收发                                                             */
/* ------------------------------------------------------------------ */

/* 一次事务发送多条命令（0x00 控制字 + n 条命令） */
static esp_err_t send_cmds(const uint8_t *cmds, size_t n)
{
    uint8_t buf[1 + 32];
    if (n > 32) {
        return ESP_ERR_INVALID_SIZE;
    }
    buf[0] = 0x00;
    memcpy(&buf[1], cmds, n);
    return i2c_master_transmit(s_dev, buf, n + 1, 100);
}

static esp_err_t flush_page(uint8_t page)
{
    uint8_t addr[3] = {
        (uint8_t)(0xB0 | page),
        (uint8_t)(0x00 | (SSD1306_X_OFFSET & 0x0F)),          /* 低列地址 */
        (uint8_t)(0x10 | ((SSD1306_X_OFFSET >> 4) & 0x0F)),   /* 高列地址 */
    };
    esp_err_t err = send_cmds(addr, sizeof(addr));
    if (err != ESP_OK) {
        return err;
    }
    s_tx[0] = 0x40;                                          /* 数据模式 */
    memcpy(&s_tx[1], s_fb[page], SSD1306_WIDTH);
    return i2c_master_transmit(s_dev, s_tx, sizeof(s_tx), 200);
}

/* ------------------------------------------------------------------ */
/* 帧缓存像素操作（内部函数，调用方必须已持锁）                             */
/* ------------------------------------------------------------------ */

static inline void fb_put_px(uint8_t x, uint8_t y, bool on)
{
    if (x >= SSD1306_WIDTH || y >= SSD1306_HEIGHT) {
        return;
    }
    uint8_t mask = (uint8_t)(1u << (y & 7));
    if (on) {
        s_fb[y >> 3][x] |= mask;
    } else {
        s_fb[y >> 3][x] &= (uint8_t)~mask;
    }
}

/* 解码一个 UTF-8 码点，推进指针；非法序列按 '?' 处理 */
static uint32_t utf8_next(const uint8_t **pp)
{
    const uint8_t *p = *pp;
    uint32_t cp;
    uint8_t c = *p;

    if (c < 0x80) {
        cp = c;
        p += 1;
    } else if ((c & 0xE0) == 0xC0 && (p[1] & 0xC0) == 0x80) {
        cp = ((uint32_t)(c & 0x1F) << 6) | (p[1] & 0x3F);
        p += 2;
    } else if ((c & 0xF0) == 0xE0 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80) {
        cp = ((uint32_t)(c & 0x0F) << 12) | ((uint32_t)(p[1] & 0x3F) << 6) | (p[2] & 0x3F);
        p += 3;
    } else if ((c & 0xF8) == 0xF0 && (p[1] & 0xC0) == 0x80 &&
               (p[2] & 0xC0) == 0x80 && (p[3] & 0xC0) == 0x80) {
        cp = ((uint32_t)(c & 0x07) << 18) | ((uint32_t)(p[1] & 0x3F) << 12) |
             ((uint32_t)(p[2] & 0x3F) << 6) | (p[3] & 0x3F);
        p += 4;
    } else {
        cp = '?';
        p += 1;
    }
    *pp = p;
    return cp;
}

static const oled_glyph12_t *font12_lookup(uint32_t cp)
{
    for (size_t i = 0; i < sizeof(s_font12) / sizeof(s_font12[0]); i++) {
        if (s_font12[i].cp == cp) {
            return &s_font12[i];
        }
    }
    return NULL;   /* 未收录的字由调用处回退成 '?' */
}

static const oled_digit_t *digit_lookup(char ch)
{
    for (size_t i = 0; i < sizeof(s_digit_font) / sizeof(s_digit_font[0]); i++) {
        if (s_digit_font[i].ch == ch) {
            return &s_digit_font[i];
        }
    }
    return NULL;
}

static void draw_glyph12(uint8_t x, uint8_t y, const oled_glyph12_t *g, bool invert)
{
    for (uint8_t r = 0; r < SSD1306_FONT12_H; r++) {
        uint16_t bits = g->rows[r];
        for (uint8_t c = 0; c < g->width; c++) {
            bool ink = (bits >> c) & 1u;
            if (invert) {
                fb_put_px((uint8_t)(x + c), (uint8_t)(y + r), !ink);   /* 白底黑字 */
            } else if (ink) {
                fb_put_px((uint8_t)(x + c), (uint8_t)(y + r), true);
            }
        }
    }
}

static void draw_digit(uint8_t x, uint8_t y, const oled_digit_t *g, bool invert)
{
    for (uint8_t r = 0; r < SSD1306_DIGIT_H; r++) {
        uint16_t bits = g->rows[r];
        for (uint8_t c = 0; c < g->width; c++) {
            bool ink = (bits >> c) & 1u;
            if (invert) {
                fb_put_px((uint8_t)(x + c), (uint8_t)(y + r), !ink);
            } else if (ink) {
                fb_put_px((uint8_t)(x + c), (uint8_t)(y + r), true);
            }
        }
    }
}

/* ------------------------------------------------------------------ */
/* 文本 / 数字绘制                                                      */
/* ------------------------------------------------------------------ */

uint8_t ssd1306_fb_text12(uint8_t x, uint8_t y, const char *text, bool invert)
{
    if (s_lock == NULL || text == NULL) {
        return x;
    }
    if (xSemaphoreTake(s_lock, portMAX_DELAY) != pdTRUE) {
        return x;
    }

    uint16_t col = x;
    const uint8_t *p = (const uint8_t *)text;
    while (*p != 0 && col < SSD1306_WIDTH) {
        uint32_t cp = utf8_next(&p);
        const oled_glyph12_t *g = font12_lookup(cp);
        if (g == NULL) {
            g = font12_lookup('?');
        }
        if (g == NULL) {
            break;
        }
        draw_glyph12((uint8_t)col, y, g, invert);
        col = (uint16_t)(col + g->width);
    }

    xSemaphoreGive(s_lock);
    return (uint8_t)((col > SSD1306_WIDTH) ? SSD1306_WIDTH : col);
}

uint8_t ssd1306_text12_width(const char *text)
{
    uint16_t w = 0;
    if (text == NULL) {
        return 0;
    }
    const uint8_t *p = (const uint8_t *)text;
    while (*p != 0) {
        uint32_t cp = utf8_next(&p);
        const oled_glyph12_t *g = font12_lookup(cp);
        if (g == NULL) {
            g = font12_lookup('?');
        }
        w = (uint16_t)(w + (g != NULL ? g->width : 6));
        if (w >= 255) {
            return 255;
        }
    }
    return (uint8_t)w;
}

void ssd1306_fb_text12_center(uint8_t y, const char *text, bool invert)
{
    uint8_t w = ssd1306_text12_width(text);
    uint8_t x = (w < SSD1306_WIDTH) ? (uint8_t)((SSD1306_WIDTH - w) / 2) : 0;
    ssd1306_fb_text12(x, y, text, invert);
}

uint8_t ssd1306_fb_num(uint8_t x, uint8_t y, const char *str, bool invert)
{
    if (s_lock == NULL || str == NULL) {
        return x;
    }
    if (xSemaphoreTake(s_lock, portMAX_DELAY) != pdTRUE) {
        return x;
    }

    uint16_t col = x;
    for (const char *p = str; *p != 0 && col < SSD1306_WIDTH; p++) {
        const oled_digit_t *g = digit_lookup(*p);
        if (g == NULL) {
            continue;
        }
        draw_digit((uint8_t)col, y, g, invert);
        col = (uint16_t)(col + g->width);
    }

    xSemaphoreGive(s_lock);
    return (uint8_t)((col > SSD1306_WIDTH) ? SSD1306_WIDTH : col);
}

uint8_t ssd1306_num_width(const char *str)
{
    uint16_t w = 0;
    if (str == NULL) {
        return 0;
    }
    for (const char *p = str; *p != 0; p++) {
        const oled_digit_t *g = digit_lookup(*p);
        if (g != NULL) {
            w = (uint16_t)(w + g->width);
        }
        if (w >= 255) {
            return 255;
        }
    }
    return (uint8_t)w;
}

/* ------------------------------------------------------------------ */
/* 初始化 / 开关                                                        */
/* ------------------------------------------------------------------ */

bool ssd1306_is_ready(void)
{
    return s_inited && s_dev != NULL;
}

bool ssd1306_is_on(void)
{
    return s_on;
}

esp_err_t ssd1306_init(i2c_master_bus_handle_t bus_handle, uint8_t addr)
{
    if (bus_handle == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    s_inited = false;
    s_addr = addr;

    if (s_lock == NULL) {
        s_lock = xSemaphoreCreateMutex();
        if (s_lock == NULL) {
            return ESP_ERR_NO_MEM;
        }
    }

    /* 允许重复初始化：先摘旧句柄，否则同地址重复挂载会返回错误 */
    if (s_dev != NULL) {
        i2c_master_bus_rm_device(s_dev);
        s_dev = NULL;
    }

    i2c_device_config_t cfg = {
        .device_address = addr,
        .scl_speed_hz = SSD1306_I2C_FREQ_HZ,
    };
    esp_err_t err = i2c_master_bus_add_device(bus_handle, &cfg, &s_dev);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "挂载设备失败: %s", esp_err_to_name(err));
        s_dev = NULL;
        return err;
    }

    vTaskDelay(pdMS_TO_TICKS(100));   /* 上电稳定 */

    /* 初始化序列合并成一次事务发送 */
    static const uint8_t init_cmds[] = {
        0xAE,             /* 关显示 */
        0xD5, 0x80,       /* 时钟分频 */
        0xA8, 0x3F,       /* 多路复用 64 行 */
        0xD3, 0x00,       /* 显示偏移 0 */
        0x40,             /* 起始行 0 */
        0x8D, 0x14,       /* 电荷泵开启 */
        0x20, 0x00,       /* 水平寻址模式 */
        0xA1,             /* 段重映射 */
        0xC8,             /* COM 反向扫描 */
        0xDA, 0x12,       /* COM 引脚配置 */
        0x81, 0xCF,       /* 对比度 */
        0xD9, 0xF1,       /* 预充电 */
        0xDB, 0x40,       /* VCOMH */
        0xA4,             /* 显示 RAM 内容 */
        0xA6,             /* 正常显示（非反色） */
        0x2E,             /* 关闭滚动 */
        0xAF,             /* 开显示 */
    };

    if (xSemaphoreTake(s_lock, portMAX_DELAY) == pdTRUE) {
        err = send_cmds(init_cmds, sizeof(init_cmds));
        xSemaphoreGive(s_lock);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "初始化命令发送失败: %s", esp_err_to_name(err));
        i2c_master_bus_rm_device(s_dev);
        s_dev = NULL;
        return err;
    }

    /* 影子缓冲置为全 1，保证第一帧一定会整屏下发 */
    memset(s_shadow, 0xFF, sizeof(s_shadow));
    memset(s_fb, 0x00, sizeof(s_fb));

    s_inited = true;
    s_on = true;

    err = ssd1306_flush();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "首帧刷新失败: %s", esp_err_to_name(err));
        s_inited = false;
        return err;
    }

    ESP_LOGI(TAG, "初始化完成 (addr=0x%02X, %dkHz)", s_addr, SSD1306_I2C_FREQ_HZ / 1000);
    return ESP_OK;
}

esp_err_t ssd1306_display_on(void)
{
    if (!ssd1306_is_ready()) {
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err = ESP_FAIL;
    if (xSemaphoreTake(s_lock, portMAX_DELAY) == pdTRUE) {
        uint8_t cmd = 0xAF;
        err = send_cmds(&cmd, 1);
        s_on = true;
        memset(s_shadow, 0xFF, sizeof(s_shadow));   /* 重新点亮后整屏重刷 */
        xSemaphoreGive(s_lock);
    }
    return err;
}

esp_err_t ssd1306_display_off(void)
{
    if (!ssd1306_is_ready()) {
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err = ESP_FAIL;
    if (xSemaphoreTake(s_lock, portMAX_DELAY) == pdTRUE) {
        uint8_t cmd = 0xAE;
        err = send_cmds(&cmd, 1);
        s_on = false;
        xSemaphoreGive(s_lock);
    }
    return err;
}

/* ------------------------------------------------------------------ */
/* 清屏 / 矩形 / 刷新                                                    */
/* ------------------------------------------------------------------ */

void ssd1306_fb_clear(void)
{
    if (s_lock == NULL) {
        return;
    }
    if (xSemaphoreTake(s_lock, portMAX_DELAY) != pdTRUE) {
        return;
    }
    memset(s_fb, 0, sizeof(s_fb));
    xSemaphoreGive(s_lock);
}

void ssd1306_fb_rect(uint8_t x, uint8_t y, uint8_t w, uint8_t h, bool on)
{
    if (s_lock == NULL || x >= SSD1306_WIDTH || y >= SSD1306_HEIGHT) {
        return;
    }
    if (xSemaphoreTake(s_lock, portMAX_DELAY) != pdTRUE) {
        return;
    }
    int x_end = (int)x + w;
    int y_end = (int)y + h;
    if (x_end > SSD1306_WIDTH) {
        x_end = SSD1306_WIDTH;
    }
    if (y_end > SSD1306_HEIGHT) {
        y_end = SSD1306_HEIGHT;
    }
    for (int yy = y; yy < y_end; yy++) {
        for (int xx = x; xx < x_end; xx++) {
            fb_put_px((uint8_t)xx, (uint8_t)yy, on);
        }
    }
    xSemaphoreGive(s_lock);
}

esp_err_t ssd1306_flush(void)
{
    if (!ssd1306_is_ready()) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!s_on) {
        return ESP_OK;   /* 屏幕关着就不用占用 I2C 带宽 */
    }

    esp_err_t err = ESP_OK;
    if (xSemaphoreTake(s_lock, portMAX_DELAY) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    for (uint8_t page = 0; page < SSD1306_PAGES; page++) {
        /* 与屏上现有内容比对，内容没变就不刷这一页 */
        if (memcmp(s_fb[page], s_shadow[page], SSD1306_WIDTH) == 0) {
            continue;
        }
        err = flush_page(page);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "刷新第 %u 页失败: %s", page, esp_err_to_name(err));
            break;
        }
        memcpy(s_shadow[page], s_fb[page], SSD1306_WIDTH);
    }
    xSemaphoreGive(s_lock);
    return err;
}

esp_err_t ssd1306_clear_screen(void)
{
    ssd1306_fb_clear();
    return ssd1306_flush();
}