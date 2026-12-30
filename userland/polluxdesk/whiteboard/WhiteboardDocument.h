#pragma once

// The whiteboard's document: a list of finished pen/eraser strokes plus the
// small text format they are persisted in.
//
// The UI never stores pixels.  Keeping the strokes instead is what makes undo
// and redo cheap, and reopening the board redraws it at the current window's
// DPI/scale instead of scaling a bitmap screenshot.  The file is deliberately
// human-readable: a broken autosave can be inspected, and hand-fixing a
// coordinate needs no editor beyond vi.

#include <cstdint>
#include <string>
#include <vector>

namespace whiteboard
{

/** The tool a stroke was made with.  An eraser stroke is an ordinary white
 *  stroke; the board's background is white, so it removes what it covers and
 *  replaying the strokes in order reproduces the same result. */
enum class Tool
{
    Pen,
    Eraser,
};

/** One sampled pointer position, in logical pixels relative to the canvas's
 *  top-left corner. */
struct Point
{
    float x = 0.0f;
    float y = 0.0f;
};

/** One continuous pen-down..pen-up gesture. */
struct Stroke
{
    Tool tool = Tool::Pen;
    /** #AARRGGBB, the same 32-bit layout as ui::UiColor. */
    uint32_t color = 0xFF1D1D1F;
    /** Line width in logical pixels. */
    float width = 4.0f;
    std::vector<Point> points;
};

/** Parsing results.  A missing autosave is a normal first run; an unreadable
 *  one is not, and the window should tell the user rather than silently throw
 *  away the file. */
enum class LoadStatus
{
    Ok,
    NotFound,
    Invalid,
};

/** Convert "#RRGGBB" or "#AARRGGBB" to 0xAARRGGBB. */
bool ParseColor(const std::string& text, uint32_t& argb);

/** Convert 0xAARRGGBB to "#AARRGGBB". */
std::string ColorString(uint32_t argb);

/** Read a board saved by Save().  On failure @p error says why, and @p strokes
 *  is left empty. */
LoadStatus Load(const std::string& path, std::vector<Stroke>& strokes,
                std::string& error);

/** Atomically replace @p path with @p strokes.  The temporary file plus
 *  rename matters here: every finished stroke autosaves, and a crash halfway
 *  through must not turn the previous complete board into half a line. */
bool Save(const std::string& path, const std::vector<Stroke>& strokes,
          std::string& error);

}  // namespace whiteboard
