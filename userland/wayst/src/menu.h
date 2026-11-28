/* See LICENSE for license information. */

/**
 * Context menu - the right-click menu with clipboard actions.
 *
 * The menu is rasterized on the CPU into an RGBA bitmap which the renderer
 * draws as a single overlay texture.  Text is rasterized with the terminal's
 * own freetype face so the menu matches the configured font.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include <ft2build.h>
#include FT_FREETYPE_H

enum
{
    MENU_ITEM_COPY = 0,
    MENU_ITEM_PASTE,
    MENU_ITEM_SELECT_ALL,
    MENU_ITEM_COUNT,
};

typedef struct
{
    bool     open;
    int32_t  x, y; /* top-left corner in window pixels */
    int32_t  w, h;
    int32_t  item_height;
    int32_t  padding;
    int32_t  hover; /* hovered item index, -1 for none */
    bool     enabled[MENU_ITEM_COUNT];
    uint8_t* raster; /* RGBA8, w * h * 4 */
    int32_t  raster_w, raster_h;
    bool     dirty;
} ContextMenu;

/**
 * Open the menu at window pixel position (x, y), clamped to stay inside a
 * window of win_w x win_h pixels.  cell_w / cell_h are the terminal cell
 * dimensions in pixels, used for sizing and text layout. */
void ContextMenu_open(ContextMenu* self,
                      int32_t      x,
                      int32_t      y,
                      int32_t      win_w,
                      int32_t      win_h,
                      int32_t      cell_w,
                      int32_t      cell_h,
                      bool         copy_enabled);

void ContextMenu_close(ContextMenu* self);

/**
 * Get the item index at the given window pixel position, -1 if the position
 * is not over an (enabled) item. */
int32_t ContextMenu_hit(const ContextMenu* self, int32_t x, int32_t y);

/**
 * Update the hovered item from the pointer position.
 * @return true if the hovered item changed */
bool ContextMenu_set_hover(ContextMenu* self, int32_t x, int32_t y);

/**
 * Rasterize the menu into an RGBA bitmap, returns the bitmap or NULL. */
const uint8_t* ContextMenu_rasterize(ContextMenu* self, FT_Face face);

void ContextMenu_destroy(ContextMenu* self);
