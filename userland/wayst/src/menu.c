/* See LICENSE for license information. */

#define _GNU_SOURCE

#include <stdlib.h>
#include <string.h>

#include "menu.h"
#include "util.h"

static const char* const g_labels[MENU_ITEM_COUNT] = {
    "Copy",
    "Paste",
    "Select All",
};

#define MENU_PADDING_MIN_WIDTH 132
#define MENU_PADDING           7
#define MENU_TEXT_PADDING      14
#define MENU_CORNER_RADIUS     5
#define MENU_ITEM_INSET        3

#define MENU_COLOR_BG       0xF7F7F9u
#define MENU_COLOR_BORDER   0xC7C7CDu
#define MENU_COLOR_TEXT     0x1D1D1Fu
#define MENU_COLOR_DISABLED 0xA1A1A7u
#define MENU_COLOR_HOVER    0x0A84FFu
#define MENU_COLOR_ON       0xFFFFFFu

static void menu_color_rgb(uint32_t color, uint8_t* r, uint8_t* g, uint8_t* b)
{
    *r = (uint8_t)((color >> 16) & 0xFF);
    *g = (uint8_t)((color >> 8) & 0xFF);
    *b = (uint8_t)(color & 0xFF);
}

static void menu_blend_pixel(uint8_t* dst, uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    uint32_t ia = 255u - a;
    dst[0]      = (uint8_t)((r * a + dst[0] * ia) / 255u);
    dst[1]      = (uint8_t)((g * a + dst[1] * ia) / 255u);
    dst[2]      = (uint8_t)((b * a + dst[2] * ia) / 255u);
    dst[3]      = (uint8_t)MIN(255u, (uint32_t)a + (uint32_t)dst[3] * ia / 255u);
}

static bool menu_inside_rounded_rect(int32_t px,
                                     int32_t py,
                                     int32_t x,
                                     int32_t y,
                                     int32_t w,
                                     int32_t h,
                                     int32_t r)
{
    if (px < x || py < y || px >= x + w || py >= y + h) {
        return false;
    }

    int32_t cx = px < x + r ? x + r : (px >= x + w - r ? x + w - r - 1 : px);
    int32_t cy = py < y + r ? y + r : (py >= y + h - r ? y + h - r - 1 : py);
    int32_t dx = px - cx, dy = py - cy;
    return dx * dx + dy * dy <= r * r;
}

static void menu_fill_rounded_rect(uint8_t* buf,
                                   int32_t  bw,
                                   int32_t  bh,
                                   int32_t  x,
                                   int32_t  y,
                                   int32_t  w,
                                   int32_t  h,
                                   int32_t  r,
                                   uint32_t color)
{
    uint8_t cr, cg, cb;
    menu_color_rgb(color, &cr, &cg, &cb);

    for (int32_t py = MAX(0, y); py < MIN(bh, y + h); ++py) {
        for (int32_t px = MAX(0, x); px < MIN(bw, x + w); ++px) {
            if (!menu_inside_rounded_rect(px, py, x, y, w, h, r)) {
                continue;
            }
            menu_blend_pixel(buf + ((size_t)py * bw + px) * 4, cr, cg, cb, 255);
        }
    }
}

static void menu_stroke_rounded_rect(uint8_t* buf,
                                     int32_t  bw,
                                     int32_t  bh,
                                     int32_t  x,
                                     int32_t  y,
                                     int32_t  w,
                                     int32_t  h,
                                     int32_t  r,
                                     uint32_t color)
{
    uint8_t cr, cg, cb;
    menu_color_rgb(color, &cr, &cg, &cb);

    for (int32_t py = MAX(0, y); py < MIN(bh, y + h); ++py) {
        for (int32_t px = MAX(0, x); px < MIN(bw, x + w); ++px) {
            if (!menu_inside_rounded_rect(px, py, x, y, w, h, r)) {
                continue;
            }
            bool edge = !menu_inside_rounded_rect(px - 1, py, x, y, w, h, r) ||
                        !menu_inside_rounded_rect(px + 1, py, x, y, w, h, r) ||
                        !menu_inside_rounded_rect(px, py - 1, x, y, w, h, r) ||
                        !menu_inside_rounded_rect(px, py + 1, x, y, w, h, r);
            if (edge) {
                menu_blend_pixel(buf + ((size_t)py * bw + px) * 4, cr, cg, cb, 255);
            }
        }
    }
}

static void menu_draw_text(FT_Face  face,
                           uint8_t* buf,
                           int32_t  bw,
                           int32_t  bh,
                           const char* text,
                           int32_t  pen_x,
                           int32_t  baseline,
                           uint32_t color)
{
    uint8_t cr, cg, cb;
    menu_color_rgb(color, &cr, &cg, &cb);

    for (const char* p = text; *p; ++p) {
        if (FT_Load_Char(face, (unsigned char)*p, FT_LOAD_RENDER | FT_LOAD_TARGET_NORMAL)) {
            continue;
        }

        FT_GlyphSlot    slot = face->glyph;
        const FT_Bitmap* bm  = &slot->bitmap;

        int32_t gx = pen_x + slot->bitmap_left;
        int32_t gy = baseline - slot->bitmap_top;

        for (uint32_t row = 0; row < bm->rows; ++row) {
            int32_t y = gy + (int32_t)row;
            if (y < 0 || y >= bh) {
                continue;
            }
            const uint8_t* src = bm->buffer + (size_t)row * bm->pitch;
            for (uint32_t col = 0; col < bm->width; ++col) {
                int32_t x = gx + (int32_t)col;
                if (x < 0 || x >= bw) {
                    continue;
                }
                uint8_t a = src[col];
                if (a) {
                    menu_blend_pixel(buf + ((size_t)y * bw + x) * 4, cr, cg, cb, a);
                }
            }
        }

        pen_x += slot->advance.x >> 6;
    }
}

void ContextMenu_open(ContextMenu* self,
                      int32_t      x,
                      int32_t      y,
                      int32_t      win_w,
                      int32_t      win_h,
                      int32_t      cell_w,
                      int32_t      cell_h,
                      bool         copy_enabled)
{
    int32_t max_chars = 0;

    for (int i = 0; i < MENU_ITEM_COUNT; ++i) {
        max_chars = MAX(max_chars, (int32_t)strlen(g_labels[i]));
    }

    self->padding     = MENU_PADDING;
    self->item_height = MAX(cell_h + 10, 26);
    self->w           = MAX(MENU_PADDING_MIN_WIDTH, max_chars * cell_w + MENU_TEXT_PADDING * 2);
    self->h           = self->padding * 2 + self->item_height * MENU_ITEM_COUNT;
    self->x           = CLAMP(x, 0, MAX(0, win_w - self->w));
    self->y           = CLAMP(y, 0, MAX(0, win_h - self->h));
    self->hover       = -1;

    self->enabled[MENU_ITEM_COPY]       = copy_enabled;
    self->enabled[MENU_ITEM_PASTE]      = true;
    self->enabled[MENU_ITEM_SELECT_ALL] = true;

    self->open  = true;
    self->dirty = true;
}

void ContextMenu_close(ContextMenu* self)
{
    self->open  = false;
    self->hover = -1;
}

int32_t ContextMenu_hit(const ContextMenu* self, int32_t x, int32_t y)
{
    if (!self->open) {
        return -1;
    }

    if (x < self->x || y < self->y || x >= self->x + self->w || y >= self->y + self->h) {
        return -1;
    }

    int32_t rel_y = y - self->y - self->padding;
    if (rel_y < 0) {
        return -1;
    }

    int32_t idx = rel_y / self->item_height;
    if (idx < 0 || idx >= MENU_ITEM_COUNT) {
        return -1;
    }

    int32_t item_y = rel_y - idx * self->item_height;
    if (item_y < MENU_ITEM_INSET || item_y >= self->item_height - MENU_ITEM_INSET) {
        return -1;
    }

    return self->enabled[idx] ? idx : -1;
}

bool ContextMenu_set_hover(ContextMenu* self, int32_t x, int32_t y)
{
    int32_t idx = ContextMenu_hit(self, x, y);
    if (idx == self->hover) {
        return false;
    }

    self->hover = idx;
    self->dirty = true;
    return true;
}

const uint8_t* ContextMenu_rasterize(ContextMenu* self, FT_Face face)
{
    if (!self->open) {
        return NULL;
    }

    size_t size = (size_t)self->w * self->h * 4;
    if (!self->raster || self->raster_w != self->w || self->raster_h != self->h) {
        free(self->raster);
        self->raster    = malloc(size);
        self->raster_w  = self->w;
        self->raster_h  = self->h;
        if (!self->raster) {
            return NULL;
        }
        self->dirty = true;
    }

    if (!self->dirty) {
        return self->raster;
    }
    self->dirty = false;

    uint8_t* buf = self->raster;
    memset(buf, 0, size);

    /* background and border */
    menu_fill_rounded_rect(
      buf, self->w, self->h, 0, 0, self->w, self->h, MENU_CORNER_RADIUS, MENU_COLOR_BG);
    menu_stroke_rounded_rect(
      buf, self->w, self->h, 0, 0, self->w, self->h, MENU_CORNER_RADIUS, MENU_COLOR_BORDER);

    if (!face || !face->size) {
        return self->raster;
    }

    int32_t ascent  = (int32_t)(face->size->metrics.ascender >> 6);
    int32_t descent = (int32_t)(face->size->metrics.descender >> 6);
    int32_t line_h  = ascent - descent;

    for (int i = 0; i < MENU_ITEM_COUNT; ++i) {
        int32_t item_y   = self->padding + i * self->item_height;
        bool    hovered  = self->hover == i && self->enabled[i];
        bool    disabled = !self->enabled[i];

        if (hovered) {
            menu_fill_rounded_rect(buf,
                                   self->w,
                                   self->h,
                                   2,
                                   item_y + 1,
                                   self->w - 4,
                                   self->item_height - 2,
                                   MENU_CORNER_RADIUS - 2,
                                   MENU_COLOR_HOVER);
        }

        int32_t baseline = item_y + (self->item_height - line_h) / 2 + ascent;
        uint32_t color   = disabled ? MENU_COLOR_DISABLED : (hovered ? MENU_COLOR_ON : MENU_COLOR_TEXT);

        menu_draw_text(face,
                       buf,
                       self->w,
                       self->h,
                       g_labels[i],
                       MENU_TEXT_PADDING,
                       baseline,
                       color);
    }

    return self->raster;
}

void ContextMenu_destroy(ContextMenu* self)
{
    free(self->raster);
    self->raster = NULL;
    self->open   = false;
}
