/**
 * @file ssd1306.h
 * @brief SSD1306 128x64 OLED 驱动（帧缓存 + 页面级增量刷新 + 统一字库绘制）
 *
 * 字库（见 oled_font.h，由 tools/gen_oled_font.py 生成）：
 *  - 文本字 12px：Fusion Pixel 像素字体，汉字/℃ 宽 12、ASCII 宽 6，高 12；
 *    中文标签、单位（℃ % hPa ppb）、启动/错误提示统一用它。
 *  - 数字大字 16px：Bahnschrift Bold 阈值化点阵，只含 0-9 . - :，
 *    所有读数与倒计时统一用它，字高、笔画、基线完全一致。
 *
 * 坐标约定：所有 x/y 均为屏幕绝对像素坐标，(0,0) 在左上角。
 */
#ifndef SSD1306_H
#define SSD1306_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "driver/i2c_master.h"
#include "esp_err.h"

#define SSD1306_WIDTH       128
#define SSD1306_HEIGHT      64
#define SSD1306_PAGES       8       /* 64 / 8 */
#define SSD1306_FONT12_H    12      /* 文本字高 */
#define SSD1306_DIGIT_H     16      /* 数字大字墨迹高 */
#define SSD1306_COLS        21      /* 12px 文本字一行最多 21 个 ASCII 字符 */

#ifndef SSD1306_I2C_FREQ_HZ
#define SSD1306_I2C_FREQ_HZ 400000
#endif

/* 部分 1.3 英寸 SH1106 模块可见区从 RAM 第 2 列开始（132 列 RAM）。
   若发现画面整体偏左、右侧被切掉几列，把这里改成 2 即可。 */
#ifndef SSD1306_X_OFFSET
#define SSD1306_X_OFFSET    0
#endif

/** 初始化（可重复调用，内部会先摘除旧句柄） */
esp_err_t ssd1306_init(i2c_master_bus_handle_t bus_handle, uint8_t addr);

/** 驱动是否可用 */
bool ssd1306_is_ready(void);

/** 显示是否处于点亮状态 */
bool ssd1306_is_on(void);

/** 开/关显示（只发 0xAF/0xAE，不重新初始化） */
esp_err_t ssd1306_display_on(void);
esp_err_t ssd1306_display_off(void);

/* ---------- 帧缓存绘制（不产生 I2C 事务） ---------- */

/** 清空帧缓存（不刷屏） */
void ssd1306_fb_clear(void);

/** 填充/挖空矩形（绝对像素坐标） */
void ssd1306_fb_rect(uint8_t x, uint8_t y, uint8_t w, uint8_t h, bool on);

/**
 * @brief 12px 文本字（UTF-8 混排：汉字/℃ 12px 宽，ASCII 6px 宽）
 * @param x    左边界像素列
 * @param y    字形框顶行（汉字墨迹从 y+1 行开始）
 * @param invert true 时反白绘制（自动铺白底、黑字，可直接叠在任意背景上）
 * @return 绘制后的下一个 x 坐标（x + 文本宽度）
 */
uint8_t ssd1306_fb_text12(uint8_t x, uint8_t y, const char *text, bool invert);

/** 12px 文本在屏幕上的像素宽度（用于居中/右对齐） */
uint8_t ssd1306_text12_width(const char *text);

/** 居中绘制一行 12px 文本（水平居中） */
void ssd1306_fb_text12_center(uint8_t y, const char *text, bool invert);

/**
 * @brief 16px 数字大字（0-9 . - :）
 * @param x  左边界像素列
 * @param y  数字墨迹顶行（占 16 行：y .. y+15）
 * @return 绘制后的下一个 x 坐标
 */
uint8_t ssd1306_fb_num(uint8_t x, uint8_t y, const char *str, bool invert);

/** 数字大字串的像素宽度（用于右对齐/居中） */
uint8_t ssd1306_num_width(const char *str);

/** 把变化的页推到屏幕（显示关闭时直接返回，不占用 I2C） */
esp_err_t ssd1306_flush(void);

/** 清屏：清帧缓存并立即刷屏 */
esp_err_t ssd1306_clear_screen(void);

#endif /* SSD1306_H */