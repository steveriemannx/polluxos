#ifndef EXAMPLES_POLLUXDESK_DISKS_DISK_WIDGETS_H_
#define EXAMPLES_POLLUXDESK_DISKS_DISK_WIDGETS_H_

// The two controls the disk window paints itself.
//
// Both exist for the same reason the activity monitor's meters do: dui lays a
// control out once, so anything whose size follows a reading -- a usage bar, a
// partition map -- cannot be built out of ordinary boxes.  A control that
// draws its own contents in Paint() can change shape as often as it likes.

#include "dui/dui.h"

#include <string>
#include <vector>

namespace diskui {

/** One slice of the disk map, as a fraction of the whole disk. */
struct Segment
{
    float       start = 0.0f;   // 0..1
    float       size = 0.0f;    // 0..1
    std::string colour;
    bool        selected = false;
};

/** The horizontal capacity map: every partition, and the free space between
 *  them, drawn to scale. */
class PartitionMap : public ui::Control
{
    typedef ui::Control BaseClass;
public:
    explicit PartitionMap(ui::Window* pWindow);

    void SetSegments(std::vector<Segment> segments);
    void SetTrackColour(const std::string& colour);

    virtual void Paint(ui::IRender* pRender, const ui::UiRect& rcPaint) override;

private:
    std::vector<Segment> m_segments;
    ui::UiColor          m_track;
};

/** A rounded track with a filled part, used for "how full is this volume". */
class UsageBar : public ui::Control
{
    typedef ui::Control BaseClass;
public:
    explicit UsageBar(ui::Window* pWindow);

    /** @param fraction 0..1; clamped.  A zero fraction draws only the track. */
    void SetFraction(float fraction);
    void SetColours(const std::string& track, const std::string& fill);

    virtual void Paint(ui::IRender* pRender, const ui::UiRect& rcPaint) override;

private:
    float       m_fraction = 0.0f;
    ui::UiColor m_track;
    ui::UiColor m_fill;
};

}  // namespace diskui

#endif  // EXAMPLES_POLLUXDESK_DISKS_DISK_WIDGETS_H_
