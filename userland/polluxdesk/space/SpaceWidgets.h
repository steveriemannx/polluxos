#ifndef EXAMPLES_POLLUXDESK_SPACE_SPACE_WIDGETS_H_
#define EXAMPLES_POLLUXDESK_SPACE_SPACE_WIDGETS_H_

// The two controls the file scanner paints itself.
//
// Both exist for the same reason the activity monitor's meters do: dui lays a
// control out once, so anything whose size follows a reading cannot be built
// out of ordinary boxes.  A control that draws its own contents in Paint() can
// change shape as often as it likes.

#include "dui/dui.h"

#include <string>

namespace spaceui {

/** A rounded track with a filled part: how much of the folder a row takes,
 *  or how far a row is into its own scan. */
class ShareBar : public ui::Control
{
    typedef ui::Control BaseClass;
public:
    explicit ShareBar(ui::Window* pWindow);

    /** @param fraction 0..1; clamped.  A zero fraction draws only the track. */
    void SetFraction(float fraction);
    void SetColours(const std::string& track, const std::string& fill);

    virtual void Paint(ui::IRender* pRender, const ui::UiRect& rcPaint) override;

private:
    float       m_fraction = 0.0f;
    ui::UiColor m_track;
    ui::UiColor m_fill;
};

/** A thin indeterminate bar: a highlight sweeps from left to right while a
 *  scan is running.  A directory's size is unknown until the walk ends, so
 *  there is no honest percentage to show -- but motion still says "working". */
class ScanStrip : public ui::Control
{
    typedef ui::Control BaseClass;
public:
    explicit ScanStrip(ui::Window* pWindow);

    void SetActive(bool active);
    /** 0..1; the caller advances it, so the strip moves at the tick's rate
     *  instead of needing an animation of its own. */
    void SetPhase(float phase);
    void SetColours(const std::string& track, const std::string& fill);

    virtual void Paint(ui::IRender* pRender, const ui::UiRect& rcPaint) override;

private:
    bool        m_active = false;
    float       m_phase = 0.0f;
    ui::UiColor m_track;
    ui::UiColor m_fill;
};

}  // namespace spaceui

#endif  // EXAMPLES_POLLUXDESK_SPACE_SPACE_WIDGETS_H_
