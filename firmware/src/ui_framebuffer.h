#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ui_icons.h"

#define UI_WIDTH   800
#define UI_HEIGHT  480

static inline uint16_t ui_rgb565(uint8_t r, uint8_t g, uint8_t b)
{
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

// Apple macOS / iOS Dark Mode Palette
#define COL_BG          ui_rgb565(0, 0, 0)         // Pure Dark Canvas
#define COL_SURFACE     ui_rgb565(28, 28, 30)      // Apple Secondary System BG (#1C1C1E)
#define COL_SURFACE2    ui_rgb565(44, 44, 46)      // Apple Tertiary System BG (#2C2C2E)
#define COL_BORDER      ui_rgb565(58, 58, 60)      // Apple Hairline Separator (#3A3A3C)
#define COL_TEXT        ui_rgb565(245, 245, 247)   // Apple Primary Label (#F5F5F7)
#define COL_MUTED       ui_rgb565(152, 152, 157)   // Apple Secondary Label (#98989D)
#define COL_DIM         ui_rgb565(99, 99, 102)     // Apple Tertiary Label (#636366)

#define COL_BLUE        ui_rgb565(10, 132, 255)    // Apple System Blue (#0A84FF)
#define COL_BLUE_DK     ui_rgb565(14, 42, 74)
#define COL_GREEN       ui_rgb565(48, 209, 88)     // Apple System Green (#30D158)
#define COL_GREEN_DK    ui_rgb565(16, 58, 28)
#define COL_ORANGE      ui_rgb565(255, 159, 10)    // Apple System Orange (#FF9F0A)
#define COL_ORANGE_DK   ui_rgb565(74, 46, 8)
#define COL_RED         ui_rgb565(255, 69, 58)     // Apple System Red (#FF453A)
#define COL_RED_DK      ui_rgb565(74, 20, 18)
#define COL_PURPLE      ui_rgb565(191, 90, 242)    // Apple System Purple (#BF5AF2)
#define COL_PURPLE_DK   ui_rgb565(56, 26, 74)
#define COL_BLACK       ui_rgb565(0, 0, 0)

typedef enum {
    UI_FONT_MONTSERRAT = 0,
    UI_FONT_INTER = 1,
    UI_FONT_JETBRAINS = 2,
    UI_FONT_PIXEL = 3
} ui_font_id_t;

bool ui_fb_init(void);
uint16_t *ui_fb_get_draw_buf(void);
uint16_t *ui_fb_get_prev_buf(void);
void ui_fb_set_font(uint8_t font_id);
int ui_fb_measure_text(const char *utf8_str, int scale);
void ui_fb_clear(uint16_t color);
void ui_fb_fill_rect(int x, int y, int w, int h, uint16_t color);
void ui_fb_draw_rect(int x, int y, int w, int h, uint16_t color);
void ui_fb_fill_round_rect(int x, int y, int w, int h, int r, uint16_t color);
void ui_fb_draw_round_rect(int x, int y, int w, int h, int r, uint16_t color);
void ui_fb_fill_circle(int cx, int cy, int r, uint16_t color);
void ui_fb_draw_line(int x0, int y0, int x1, int y1, uint16_t color);
void ui_fb_draw_icon16(int x, int y, ui_icon_id_t icon, uint16_t fg);
void ui_fb_draw_text(int x, int y, const char *utf8_str, uint16_t fg, int scale, int max_chars);
void ui_fb_draw_text_centered(int x, int y, int w, int h, const char *utf8_str, uint16_t fg, int scale);
void ui_fb_draw_button(int x, int y, int w, int h, int r, uint16_t bg, uint16_t border,
                       ui_icon_id_t icon, uint16_t icon_col,
                       const char *label, uint16_t txt_col, int scale);
void ui_fb_draw_text_wrap(int x, int y, int max_w, int max_lines, const char *utf8_str, uint16_t fg, int scale);
void ui_fb_commit_prev(void);
