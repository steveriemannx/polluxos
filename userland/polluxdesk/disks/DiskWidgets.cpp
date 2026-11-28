#include "DiskWidgets.h"

#include <algorithm>

namespace diskui {

// ---------------------------------------------------------------------------
// PartitionMap
// ---------------------------------------------------------------------------
PartitionMap::PartitionMap(ui::Window* pWindow)
    : ui::Control(pWindow)
{
    SetMouseEnabled(false);
}

void PartitionMap::SetSegments(std::vector<Segment> segments)
{
    m_segments = std::move(segments);
    Invalidate();
}

void PartitionMap::SetTrackColour(const std::string& colour)
{
    m_track = GetUiColor(colour);
    Invalidate();
}

void PartitionMap::Paint(ui::IRender* pRender, const ui::UiRect& rcPaint)
{
    BaseClass::Paint(pRender, rcPaint);

    const ui::UiRect rc = GetRect();
    if (rc.IsEmpty() || rc.Width() < 4 || rc.Height() < 4) {
        return;
    }
    const float left = static_cast<float>(rc.left);
    const float right = static_cast<float>(rc.right);
    const float top = static_cast<float>(rc.top);
    const float bottom = static_cast<float>(rc.bottom);
    const float radius = (bottom - top) / 2.0f;

    pRender->FillRoundRect(ui::UiRectF(left, top, right, bottom), radius,
                           radius, m_track);

    const float width = right - left;
    for (const Segment& segment : m_segments) {
        if (segment.size <= 0.0f) {
            continue;
        }
        float x0 = left + width * segment.start;
        float x1 = x0 + width * segment.size;
        x0 = (std::max)(x0, left);
        x1 = (std::min)(x1, right);
        // One pixel of air on each side keeps two adjacent partitions from
        // reading as one block without eating a small partition entirely.
        if (x1 - x0 > 3.0f) {
            x0 += 1.0f;
            x1 -= 1.0f;
        }
        if (x1 - x0 < 1.0f) {
            continue;
        }
        const float r = (std::min)(radius, (x1 - x0) / 2.0f);
        pRender->FillRoundRect(ui::UiRectF(x0, top, x1, bottom), r, r,
                               GetUiColor(segment.colour));
        if (segment.selected && x1 - x0 > 6.0f) {
            pRender->DrawRect(ui::UiRectF(x0, top, x1, bottom),
                              GetUiColor("#FFFFFFFF"), 1.5f, true);
        }
    }
}

// ---------------------------------------------------------------------------
// UsageBar
// ---------------------------------------------------------------------------
UsageBar::UsageBar(ui::Window* pWindow)
    : ui::Control(pWindow)
{
    SetMouseEnabled(false);
}

void UsageBar::SetFraction(float fraction)
{
    if (fraction < 0.0f) {
        fraction = 0.0f;
    }
    if (fraction > 1.0f) {
        fraction = 1.0f;
    }
    if (fraction > m_fraction ? fraction - m_fraction < 0.004f
                              : m_fraction - fraction < 0.004f) {
        return;
    }
    m_fraction = fraction;
    Invalidate();
}

void UsageBar::SetColours(const std::string& track, const std::string& fill)
{
    m_track = GetUiColor(track);
    m_fill = GetUiColor(fill);
    Invalidate();
}

void UsageBar::Paint(ui::IRender* pRender, const ui::UiRect& rcPaint)
{
    BaseClass::Paint(pRender, rcPaint);

    const ui::UiRect rc = GetRect();
    if (rc.IsEmpty()) {
        return;
    }
    const float radius = static_cast<float>(rc.Height()) / 2.0f;
    const float left = static_cast<float>(rc.left);
    const float right = static_cast<float>(rc.right);
    const float top = static_cast<float>(rc.top);
    const float bottom = static_cast<float>(rc.bottom);

    pRender->FillRoundRect(ui::UiRectF(left, top, right, bottom), radius,
                           radius, m_track);
    if (m_fraction <= 0.0f) {
        return;
    }
    float width = (right - left) * m_fraction;
    // A nearly empty volume should still read as a pill, not a sliver.
    if (width < (bottom - top)) {
        width = bottom - top;
    }
    if (width > right - left) {
        width = right - left;
    }
    pRender->FillRoundRect(ui::UiRectF(left, top, left + width, bottom),
                           radius, radius, m_fill);
}

}  // namespace diskui
