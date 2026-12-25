#include "ui_framebuffer.h"
#include "ui_font.h"
#include "ui_fonts_aa.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"

static const char *TAG = "ui_fb";

static uint16_t *s_draw = NULL;
static uint16_t *s_prev = NULL;
static uint8_t s_font_id = UI_FONT_MONTSERRAT;

void ui_fb_set_font(uint8_t font_id)
{
    s_font_id = (font_id <= UI_FONT_PIXEL) ? font_id : UI_FONT_MONTSERRAT;
}

static inline uint16_t blend_rgb565_4(uint16_t bg, uint16_t fg, uint8_t a4)
{
    if (a4 == 0) return bg;
    if (a4 >= 15) return fg;
    uint32_t inv = 15 - a4;
    uint32_t br = (bg >> 11) & 0x1F, bgc = (bg >> 5) & 0x3F, bb = bg & 0x1F;
    uint32_t fr = (fg >> 11) & 0x1F, fgc = (fg >> 5) & 0x3F, fb = fg & 0x1F;
    uint32_t r = (fr * a4 + br * inv + 7) / 15;
    uint32_t g = (fgc * a4 + bgc * inv + 7) / 15;
    uint32_t b = (fb * a4 + bb * inv + 7) / 15;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static inline void blend_px(int x, int y, uint16_t fg, uint8_t a4)
{
    if ((unsigned)x < UI_WIDTH && (unsigned)y < UI_HEIGHT && a4 > 0) {
        if (a4 >= 15) {
            s_draw[y * UI_WIDTH + x] = fg;
        } else {
            uint16_t *dst = &s_draw[y * UI_WIDTH + x];
            *dst = blend_rgb565_4(*dst, fg, a4);
        }
    }
}

bool ui_fb_init(void)
{
    size_t sz = (size_t)UI_WIDTH * UI_HEIGHT * sizeof(uint16_t);
    s_draw = heap_caps_calloc(1, sz, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_prev = heap_caps_calloc(1, sz, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_draw || !s_prev) {
        ESP_LOGE(TAG, "Failed to allocate PSRAM framebuffers (%u bytes x2)", (unsigned)sz);
        return false;
    }
    // Fill prev with 0xFFFF so first flush pushes entire screen
    memset(s_prev, 0xFF, sz);
    ESP_LOGI(TAG, "Allocated 800x480 RGB565 double framebuffers in PSRAM (%u KB total)",
             (unsigned)((sz * 2) / 1024));
    return true;
}

uint16_t *ui_fb_get_draw_buf(void) { return s_draw; }
uint16_t *ui_fb_get_prev_buf(void) { return s_prev; }

void ui_fb_commit_prev(void)
{
    if (s_draw && s_prev) {
        memcpy(s_prev, s_draw, (size_t)UI_WIDTH * UI_HEIGHT * sizeof(uint16_t));
    }
}

static inline void put_px(int x, int y, uint16_t c)
{
    if ((unsigned)x < UI_WIDTH && (unsigned)y < UI_HEIGHT) {
        s_draw[y * UI_WIDTH + x] = c;
    }
}

void ui_fb_clear(uint16_t color)
{
    if (!s_draw) return;
    size_t total = (size_t)UI_WIDTH * UI_HEIGHT;
    for (size_t i = 0; i < total; i++) s_draw[i] = color;
}

void ui_fb_fill_rect(int x, int y, int w, int h, uint16_t color)
{
    if (!s_draw || w <= 0 || h <= 0) return;
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w > UI_WIDTH ? UI_WIDTH : x + w;
    int y1 = y + h > UI_HEIGHT ? UI_HEIGHT : y + h;
    for (int py = y0; py < y1; py++) {
        uint16_t *row = &s_draw[py * UI_WIDTH + x0];
        for (int px = x0; px < x1; px++) *row++ = color;
    }
}

void ui_fb_draw_rect(int x, int y, int w, int h, uint16_t color)
{
    if (w <= 0 || h <= 0) return;
    ui_fb_fill_rect(x, y, w, 1, color);
    ui_fb_fill_rect(x, y + h - 1, w, 1, color);
    ui_fb_fill_rect(x, y, 1, h, color);
    ui_fb_fill_rect(x + w - 1, y, 1, h, color);
}

void ui_fb_fill_round_rect(int x, int y, int w, int h, int r, uint16_t color)
{
    if (r <= 1) {
        ui_fb_fill_rect(x, y, w, h, color);
        return;
    }
    ui_fb_fill_rect(x + r, y, w - 2 * r, h, color);
    ui_fb_fill_rect(x, y + r, r, h - 2 * r, color);
    ui_fb_fill_rect(x + w - r, y + r, r, h - 2 * r, color);
    for (int dy = 0; dy < r; dy++) {
        for (int dx = 0; dx < r; dx++) {
            float ox = (float)(r - 1 - dx);
            float oy = (float)(r - 1 - dy);
            float dist = sqrtf(ox * ox + oy * oy);
            float cov = (float)r + 0.5f - dist;
            if (cov > 0.0f) {
                uint8_t a4 = cov >= 1.0f ? 15 : (uint8_t)(cov * 15.0f + 0.5f);
                blend_px(x + dx, y + dy, color, a4);
                blend_px(x + w - 1 - dx, y + dy, color, a4);
                blend_px(x + dx, y + h - 1 - dy, color, a4);
                blend_px(x + w - 1 - dx, y + h - 1 - dy, color, a4);
            }
        }
    }
}

void ui_fb_draw_round_rect(int x, int y, int w, int h, int r, uint16_t color)
{
    if (r <= 1) {
        ui_fb_draw_rect(x, y, w, h, color);
        return;
    }
    ui_fb_fill_rect(x + r, y, w - 2 * r, 1, color);
    ui_fb_fill_rect(x + r, y + h - 1, w - 2 * r, 1, color);
    ui_fb_fill_rect(x, y + r, 1, h - 2 * r, color);
    ui_fb_fill_rect(x + w - 1, y + r, 1, h - 2 * r, color);
    for (int dy = 0; dy < r; dy++) {
        for (int dx = 0; dx < r; dx++) {
            float ox = (float)(r - 1 - dx);
            float oy = (float)(r - 1 - dy);
            float dist = sqrtf(ox * ox + oy * oy);
            float cov = 1.0f - fabsf(dist - ((float)r - 0.5f));
            if (cov > 0.0f) {
                uint8_t a4 = cov >= 1.0f ? 15 : (uint8_t)(cov * 15.0f + 0.5f);
                blend_px(x + dx, y + dy, color, a4);
                blend_px(x + w - 1 - dx, y + dy, color, a4);
                blend_px(x + dx, y + h - 1 - dy, color, a4);
                blend_px(x + w - 1 - dx, y + h - 1 - dy, color, a4);
            }
        }
    }
}

void ui_fb_fill_circle(int cx, int cy, int r, uint16_t color)
{
    for (int dy = -r - 1; dy <= r + 1; dy++) {
        for (int dx = -r - 1; dx <= r + 1; dx++) {
            float dist = sqrtf((float)(dx * dx + dy * dy));
            float cov = (float)r + 0.5f - dist;
            if (cov > 0.0f) {
                uint8_t a4 = cov >= 1.0f ? 15 : (uint8_t)(cov * 15.0f + 0.5f);
                blend_px(cx + dx, cy + dy, color, a4);
            }
        }
    }
}

void ui_fb_draw_line(int x0, int y0, int x1, int y1, uint16_t color)
{
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        put_px(x0, y0, color);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

// Decode next UTF-8 codepoint and fold Vietnamese Latin characters to ASCII
static char next_ascii_char(const char **p)
{
    const unsigned char *s = (const unsigned char *)(*p);
    if (!*s) return 0;
    if (*s < 0x80) {
        (*p)++;
        return (char)*s;
    }
    uint32_t cp = '?';
    if ((*s & 0xE0) == 0xC0 && s[1]) {
        cp = ((s[0] & 0x1F) << 6) | (s[1] & 0x3F);
        (*p) += 2;
    } else if ((*s & 0xF0) == 0xE0 && s[1] && s[2]) {
        cp = ((s[0] & 0x0F) << 12) | ((s[1] & 0x3F) << 6) | (s[2] & 0x3F);
        (*p) += 3;
    } else if ((*s & 0xF8) == 0xF0 && s[1] && s[2] && s[3]) {
        cp = ((s[0] & 0x07) << 18) | ((s[1] & 0x3F) << 12) | ((s[2] & 0x3F) << 6) | (s[3] & 0x3F);
        (*p) += 4;
    } else {
        (*p)++;
        return ' ';
    }

    if (cp == 0x0110) return 'D';
    if (cp == 0x0111) return 'd';
    if ((cp >= 0x00C0 && cp <= 0x00C5) || cp == 0x0102 || (cp >= 0x1EA0 && cp <= 0x1EB6 && (cp & 1) == 0)) return 'A';
    if ((cp >= 0x00E0 && cp <= 0x00E5) || cp == 0x0103 || (cp >= 0x1EA1 && cp <= 0x1EB7 && (cp & 1) == 1)) return 'a';
    if ((cp >= 0x00C8 && cp <= 0x00CB) || (cp >= 0x1EB8 && cp <= 0x1EC6 && (cp & 1) == 0)) return 'E';
    if ((cp >= 0x00E8 && cp <= 0x00EB) || (cp >= 0x1EB9 && cp <= 0x1EC7 && (cp & 1) == 1)) return 'e';
    if ((cp >= 0x00CC && cp <= 0x00CF) || cp == 0x0128 || cp == 0x1EC8 || cp == 0x1ECA) return 'I';
    if ((cp >= 0x00EC && cp <= 0x00EF) || cp == 0x0129 || cp == 0x1EC9 || cp == 0x1ECB) return 'i';
    if ((cp >= 0x00D2 && cp <= 0x00D6) || cp == 0x01A0 || (cp >= 0x1ECC && cp <= 0x1EE2 && (cp & 1) == 0)) return 'O';
    if ((cp >= 0x00F2 && cp <= 0x00F6) || cp == 0x01A1 || (cp >= 0x1ECD && cp <= 0x1EE3 && (cp & 1) == 1)) return 'o';
    if ((cp >= 0x00D9 && cp <= 0x00DC) || cp == 0x01AF || (cp >= 0x1EE4 && cp <= 0x1EF0 && (cp & 1) == 0)) return 'U';
    if ((cp >= 0x00F9 && cp <= 0x00FC) || cp == 0x01B0 || (cp >= 0x1EE5 && cp <= 0x1EF1 && (cp & 1) == 1)) return 'u';
    if (cp == 0x00DD || cp == 0x1EF2 || cp == 0x1EF4 || cp == 0x1EF6 || cp == 0x1EF8) return 'Y';
    if (cp == 0x00FD || cp == 0x1EF3 || cp == 0x1EF5 || cp == 0x1EF7 || cp == 0x1EF9) return 'y';
    if (cp == 0x00B7 || cp == 0x2022) return '*';
    if (cp == 0x2013 || cp == 0x2014) return '-';
    return ' ';
}

static void draw_glyph(int x, int y, char c, uint16_t fg, int scale)
{
    if (c < 0x20 || c > 0x7E) c = ' ';
    const uint8_t *rows = UI_FONT_8X8[c - 0x20];
    for (int ry = 0; ry < 8; ry++) {
        uint8_t bits = rows[ry];
        if (!bits) continue;
        for (int rx = 0; rx < 8; rx++) {
            if (bits & (0x80 >> rx)) {
                if (scale == 1) {
                    put_px(x + rx, y + ry, fg);
                } else {
                    ui_fb_fill_rect(x + rx * scale, y + ry * scale, scale, scale, fg);
                }
            }
        }
    }
}

void ui_fb_draw_icon16(int x, int y, ui_icon_id_t icon, uint16_t fg)
{
    if (!s_draw || icon < 0 || icon >= ICON_COUNT) return;
    const uint16_t *rows = UI_ICONS_16X16[icon];
    for (int ry = 0; ry < 16; ry++) {
        uint16_t bits = rows[ry];
        if (!bits) continue;
        for (int rx = 0; rx < 16; rx++) {
            if (bits & (0x8000 >> rx)) {
                put_px(x + rx, y + ry, fg);
            }
        }
    }
}

static const aa_font_t *get_aa_font(int scale)
{
    if (s_font_id >= UI_FONT_PIXEL) return NULL;
    int sidx = (scale <= 1) ? 0 : (scale == 2 ? 1 : 2);
    return UI_AA_FONTS[s_font_id][sidx];
}

static int draw_glyph_aa(int x, int y, char c, uint16_t fg, const aa_font_t *f)
{
    // Crisp LCD S-curve contrast LUT: removes faint blurry halo on 800x480 TN RGB565 panel
    // while keeping smooth anti-aliased curves and razor-sharp solid stems.
    static const uint8_t CRISP_LUT[16] = {
        0, 0, 1, 3, 5, 8, 10, 12, 13, 14, 15, 15, 15, 15, 15, 15
    };
    if (c < 0x20 || c > 0x7E) c = ' ';
    const aa_glyph_t *g = &f->glyphs[c - 0x20];
    if (g->w > 0 && g->h > 0) {
        const uint8_t *bm = f->bitmap + g->offset;
        int gx = x + g->xoff;
        int gy = y + g->yoff;
        int total = (int)g->w * (int)g->h;
        for (int idx = 0; idx < total; idx++) {
            uint8_t byte = bm[idx >> 1];
            uint8_t raw = (idx & 1) ? (byte & 0x0F) : (byte >> 4);
            uint8_t a4 = CRISP_LUT[raw];
            if (a4) {
                int rx = idx % g->w;
                int ry = idx / g->w;
                blend_px(gx + rx, gy + ry, fg, a4);
            }
        }
    }
    return g->adv;
}

// Compute exact visual ink bounding box (width, min_y, max_y) for pixel-perfect button centering
static void measure_text_visual(const char *utf8_str, int scale, int *out_w, int *out_top, int *out_bot)
{
    const aa_font_t *f = get_aa_font(scale);
    int w = 0;
    int top = 999;
    int bot = -999;
    if (utf8_str && scale >= 1) {
        const char *p = utf8_str;
        while (*p) {
            char c = next_ascii_char(&p);
            if (!c) break;
            if (f) {
                if (c < 0x20 || c > 0x7E) c = ' ';
                const aa_glyph_t *g = &f->glyphs[c - 0x20];
                w += g->adv;
                if (g->w > 0 && g->h > 0) {
                    int gt = (int)g->yoff;
                    int gb = (int)g->yoff + (int)g->h;
                    // Ignore descenders below baseline for optical vertical centering (Apple HIG)
                    if (gb > (int)f->baseline + 1) gb = (int)f->baseline + 1;
                    if (gt < top) top = gt;
                    if (gb > bot) bot = gb;
                }
            } else {
                w += 8 * scale;
                top = 0;
                bot = 7 * scale;
            }
        }
    }
    if (top > bot) {
        top = 0;
        bot = f ? (int)f->baseline : (7 * scale);
    }
    if (out_w) *out_w = w;
    if (out_top) *out_top = top;
    if (out_bot) *out_bot = bot;
}

int ui_fb_measure_text(const char *utf8_str, int scale)
{
    if (!utf8_str || scale < 1) return 0;
    const aa_font_t *f = get_aa_font(scale);
    const char *p = utf8_str;
    int w = 0;
    while (*p) {
        char c = next_ascii_char(&p);
        if (!c) break;
        if (f) {
            if (c < 0x20 || c > 0x7E) c = ' ';
            w += f->glyphs[c - 0x20].adv;
        } else {
            w += 8 * scale;
        }
    }
    return w;
}

void ui_fb_draw_text(int x, int y, const char *utf8_str, uint16_t fg, int scale, int max_chars)
{
    if (!s_draw || !utf8_str || scale < 1) return;
    const aa_font_t *f = get_aa_font(scale);
    const char *p = utf8_str;
    int count = 0;
    int cx = x;
    int step = 8 * scale;
    while (*p) {
        if (max_chars > 0 && count >= max_chars) break;
        char c = next_ascii_char(&p);
        if (!c) break;
        if (f) {
            cx += draw_glyph_aa(cx, y, c, fg, f);
        } else {
            draw_glyph(cx, y, c, fg, scale);
            cx += step;
        }
        count++;
    }
}

void ui_fb_draw_text_centered(int x, int y, int w, int h, const char *utf8_str, uint16_t fg, int scale)
{
    if (!s_draw || !utf8_str || !utf8_str[0] || scale < 1) return;
    int tw = 0, top = 0, bot = 0;
    measure_text_visual(utf8_str, scale, &tw, &top, &bot);
    int tx = x + (w - tw) / 2;
    int ty = y + (h - (bot - top)) / 2 - top;
    ui_fb_draw_text(tx, ty, utf8_str, fg, scale, 0);
}

void ui_fb_draw_button(int x, int y, int w, int h, int r, uint16_t bg, uint16_t border,
                       ui_icon_id_t icon, uint16_t icon_col,
                       const char *label, uint16_t txt_col, int scale)
{
    ui_fb_fill_round_rect(x, y, w, h, r, bg);
    // Subtle 1px Apple-style top inner highlight for crisp button depth
    if (w > 2 * r + 4 && h >= 28) {
        for (int px = x + r; px < x + w - r; px++) {
            blend_px(px, y + 1, ui_rgb565(255, 255, 255), 2);
        }
    }
    ui_fb_draw_round_rect(x, y, w, h, r, border);

    bool has_icon = (icon >= 0 && icon < ICON_COUNT);
    bool has_text = (label && label[0]);

    if (has_icon && !has_text) {
        ui_fb_draw_icon16(x + (w - 16) / 2, y + (h - 16) / 2, icon, icon_col);
        return;
    }
    if (!has_icon && has_text) {
        ui_fb_draw_text_centered(x, y, w, h, label, txt_col, scale);
        return;
    }
    if (has_icon && has_text) {
        int tw = 0, top = 0, bot = 0;
        measure_text_visual(label, scale, &tw, &top, &bot);
        const int gap = 7;
        int total_w = 16 + gap + tw;
        int sx = x + (w - total_w) / 2;
        int iy = y + (h - 16) / 2;
        int ty = y + (h - (bot - top)) / 2 - top;
        ui_fb_draw_icon16(sx, iy, icon, icon_col);
        ui_fb_draw_text(sx + 16 + gap, ty, label, txt_col, scale, 0);
    }
}

void ui_fb_draw_text_wrap(int x, int y, int max_w, int max_lines, const char *utf8_str, uint16_t fg, int scale)
{
    if (!s_draw || !utf8_str || scale < 1 || max_w <= 0 || max_lines <= 0) return;
    const aa_font_t *f = get_aa_font(scale);
    int line_h = f ? (int)f->line_h + 2 : 10 * scale;
    int step = 8 * scale;

    const char *p = utf8_str;
    int row = 0;
    int cx = x;
    while (*p && row < max_lines) {
        char c = next_ascii_char(&p);
        if (!c) break;
        if (c == '\n') {
            row++;
            cx = x;
            continue;
        }
        int adv = f ? f->glyphs[(c >= 0x20 && c <= 0x7E) ? (c - 0x20) : 0].adv : step;
        if (cx - x + adv > max_w) {
            row++;
            cx = x;
            if (row >= max_lines) break;
            if (c == ' ') continue;
        }
        if (f) {
            cx += draw_glyph_aa(cx, y + row * line_h, c, fg, f);
        } else {
            draw_glyph(cx, y + row * line_h, c, fg, scale);
            cx += step;
        }
    }
}
