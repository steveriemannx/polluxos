#include "SpaceWidgets.h"

#include <algorithm>
#include <cmath>

namespace spaceui {

// ---------------------------------------------------------------------------
// ShareBar
// ---------------------------------------------------------------------------
ShareBar::ShareBar(ui::Window* pWindow)
    : ui::Control(pWindow)
{
    SetMouseEnabled(false);
}

void ShareBar::SetFraction(float fraction)
{
    if (fraction < 0.0f) {
        fraction = 0.0f;
    }
    if (fraction > 1.0f) {
        fraction = 1.0f;
    }
    const float delta = fraction > m_fraction ? fraction - m_fraction
                                              : m_fraction - fraction;
    if (delta < 0.004f) {
        return;
    }
    m_fraction = fraction;
    Invalidate();
}

void ShareBar::SetColours(const std::string& track, const std::string& fill)
{
    m_track = GetUiColor(track);
    m_fill = GetUiColor(fill);
    Invalidate();
}

void ShareBar::Paint(ui::IRender* pRender, const ui::UiRect& rcPaint)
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
    // A nearly empty row should still read as a pill, not a sliver.
    if (width < (bottom - top)) {
        width = bottom - top;
    }
    if (width > right - left) {
        width = right - left;
    }
    pRender->FillRoundRect(ui::UiRectF(left, top, left + width, bottom),
                           radius, radius, m_fill);
}

// ---------------------------------------------------------------------------
// ScanStrip
// ---------------------------------------------------------------------------
ScanStrip::ScanStrip(ui::Window* pWindow)
    : ui::Control(pWindow)
{
    SetMouseEnabled(false);
}

void ScanStrip::SetActive(bool active)
{
    if (m_active == active) {
        return;
    }
    m_active = active;
    Invalidate();
}

void ScanStrip::SetPhase(float phase)
{
    if (!m_active) {
        return;
    }
    // Wrapping keeps the number small; the paint works modulo the travel.
    m_phase = phase - std::floor(phase);
    Invalidate();
}

void ScanStrip::SetColours(const std::string& track, const std::string& fill)
{
    m_track = GetUiColor(track);
    m_fill = GetUiColor(fill);
    Invalidate();
}

void ScanStrip::Paint(ui::IRender* pRender, const ui::UiRect& rcPaint)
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
    if (!m_active || right - left < 8.0f) {
        return;
    }

    // The highlight enters from the left and leaves to the right; there is no
    // second copy behind it, so a sweep never looks like two bars.
    const float width = right - left;
    const float segment = (std::max)(width * 0.22f, 18.0f);
    const float x = left + m_phase * (width + segment) - segment;
    const float x0 = (std::max)(x, left);
    const float x1 = (std::min)(x + segment, right);
    if (x1 - x0 < 1.0f) {
        return;
    }
    pRender->FillRoundRect(ui::UiRectF(x0, top, x1, bottom), radius, radius,
                           m_fill);
}

}  // namespace spaceui
