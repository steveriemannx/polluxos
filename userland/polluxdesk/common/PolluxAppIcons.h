#pragma once

// Image strings for the app tiles the dock and the launchpad draw.
//
// One asset needs special handling: `public/filesystem/drive-harddisk.svg`, the
// disk manager's icon.  Its artwork sits in the *left* 16 of its 20-unit canvas
// (the viewBox is "2,-2,18,16" and the drawing does not fill the canvas it
// declares), so dui -- which decodes the icon at its own size and then draws
// that bitmap into the tile -- puts the drive a few pixels left of centre and
// clips its lower edge.  At a 44 px icon that is ~5 px left, at 52 px ~7 px:
// exactly the "icon is not centred" a person sees in the Dock and Launchpad.
//
// The fix is to draw the bitmap into a destination rect shifted by the
// artwork's own offset, as a fraction of the icon:
//
//     x: 7.5 / 20 - 0.5 = +0.125 * image   (artwork centre is 7.5 of 20 units)
//     y: 11 / 20 - 0.5  = -0.050 * image   (artwork centre is 11 of 20 units)
//
// Every other icon in the theme fills its canvas and is left alone.  If the
// asset is ever replaced with a properly centred drawing, delete the special
// case here and nothing else needs to know.

#include <string>

namespace pollux
{

/** The bkimage attribute string for one app tile.
 *
 *  @param icon      resource path, e.g. "public/filesystem/drive-harddisk.svg"
 *  @param imageSize the icon's drawn size in pixels (44 in the Dock, 52 in the
 *                   Launchpad -- both are inset inside a 56 px tile)
 *  @param tileSize  the tile control's size, used to centre the icon first
 */
inline std::string TileIconImage(const char* icon, int imageSize, int tileSize)
{
    if (imageSize < 4) {
        imageSize = 4;
    }
    if (tileSize < imageSize) {
        tileSize = imageSize;
    }
    const std::string file = std::string("file='") + icon + "'";
    if (std::string(icon) != "public/filesystem/drive-harddisk.svg") {
        // The common case: draw the icon at its size, centred in the tile.
        return file + " width='" + std::to_string(imageSize) + "' height='" +
               std::to_string(imageSize) + "' halign='center' valign='center'";
    }

    const int inset = (tileSize - imageSize) / 2;
    const int dx = inset + (imageSize + 4) / 8;         // +0.125 * imageSize
    const int dy = inset - (2 * imageSize + 20) / 40;   // -0.050 * imageSize
    return file + " dest='" + std::to_string(dx) + "," + std::to_string(dy) +
           "," + std::to_string(dx + imageSize) + "," +
           std::to_string(dy + imageSize) + "'";
}

}  // namespace pollux
