#include "WhiteboardCanvas.h"

#include "dui/Image/ImageUtil.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>

namespace whiteboard
{

namespace
{

constexpr float kCornerRadius = 16.0f;
constexpr float kMinimumPointDistance = 0.75f;
constexpr uint32_t kPaperColor = 0xFFFFFFFF;
constexpr uint32_t kHintColor = 0xFFB6BAC4;

// A whiteboard eraser should remove more than the pen puts down, and the
// selected "thin/medium/thick" setting still has to mean something for it.
float EraserWidth(float penWidth)
{
    return (std::min)(96.0f, penWidth * 3.0f + 9.0f);
}

}  // namespace

WhiteboardCanvas::WhiteboardCanvas(ui::Window* pWindow)
    : BaseClass(pWindow)
{
    SetMouseEnabled(true);
    SetCursorType(ui::CursorType::kCursorCross);
    SetAttribute("width", "stretch");
    SetAttribute("height", "stretch");
}

void WhiteboardCanvas::SetDocument(std::vector<Stroke> strokes)
{
    m_strokes = std::move(strokes);
    m_undo.clear();
    m_redo.clear();
    m_drawing = false;
    m_current = Stroke();
    Invalidate();
}

void WhiteboardCanvas::SetTool(Tool tool)
{
    if (m_tool == tool) {
        return;
    }
    m_tool = tool;
    // Do not leave an unfinished gesture in the old tool's colour if the user
    // presses a tool shortcut while still holding the pointer down.
    if (m_drawing) {
        FinishStroke();
    }
    Invalidate();
}

void WhiteboardCanvas::SetColor(ui::UiColor color)
{
    m_color = color;
}

void WhiteboardCanvas::SetWidth(float width)
{
    m_width = (std::max)(1.0f, (std::min)(32.0f, width));
}

void WhiteboardCanvas::SetSurfaceBorder(ui::UiColor color)
{
    m_surfaceBorder = color;
    Invalidate();
}

void WhiteboardCanvas::SetChangeHandler(std::function<void()> handler)
{
    m_onChanged = std::move(handler);
}

void WhiteboardCanvas::Changed()
{
    if (m_onChanged) {
        m_onChanged();
    }
}

ui::UiPointF WhiteboardCanvas::LocalPoint(const ui::UiPoint& point) const
{
    const ui::UiRect rc = GetRect();
    return ui::UiPointF(static_cast<float>(point.x - rc.left),
                        static_cast<float>(point.y - rc.top));
}

void WhiteboardCanvas::BeginStroke(const ui::UiPoint& point)
{
    if (m_drawing) {
        return;
    }
    m_current = Stroke();
    m_current.tool = m_tool;
    m_current.color = (m_tool == Tool::Eraser
                           ? ui::UiColor(kPaperColor)
                           : m_color)
                          .GetARGB();
    m_current.width = m_tool == Tool::Eraser ? EraserWidth(m_width) : m_width;
    m_current.points.push_back(
        Point{ LocalPoint(point).x, LocalPoint(point).y });
    m_drawing = true;
    Invalidate();
}

void WhiteboardCanvas::ExtendStroke(const ui::UiPoint& point)
{
    if (!m_drawing || m_current.points.empty()) {
        return;
    }
    const ui::UiPointF local = LocalPoint(point);
    const Point& last = m_current.points.back();
    const float dx = local.x - last.x;
    const float dy = local.y - last.y;
    if (dx * dx + dy * dy <
        kMinimumPointDistance * kMinimumPointDistance) {
        return;
    }
    m_current.points.push_back(Point{ local.x, local.y });
    Invalidate();
}

void WhiteboardCanvas::FinishStroke()
{
    if (!m_drawing) {
        return;
    }
    m_drawing = false;
    if (m_current.points.empty()) {
        Invalidate();
        return;
    }

    m_strokes.push_back(std::move(m_current));
    m_current = Stroke();

    Action action;
    action.kind = Action::Kind::AddStroke;
    action.stroke = m_strokes.back();
    m_redo.clear();
    PushUndo(std::move(action));
    Invalidate();
    Changed();
}

void WhiteboardCanvas::PushUndo(Action action)
{
    m_undo.push_back(std::move(action));
    if (m_undo.size() > kMaxHistory) {
        m_undo.erase(m_undo.begin());
    }
}

bool WhiteboardCanvas::Clear()
{
    if (m_drawing || m_strokes.empty()) {
        return false;
    }
    Action action;
    action.kind = Action::Kind::Clear;
    action.cleared = m_strokes;
    m_strokes.clear();
    m_redo.clear();
    PushUndo(std::move(action));
    Invalidate();
    Changed();
    return true;
}

bool WhiteboardCanvas::Undo()
{
    if (m_drawing || m_undo.empty()) {
        return false;
    }
    Action action = std::move(m_undo.back());
    m_undo.pop_back();
    if (action.kind == Action::Kind::AddStroke) {
        if (m_strokes.empty()) {
            m_undo.push_back(std::move(action));
            return false;
        }
        m_strokes.pop_back();
    } else {
        m_strokes = action.cleared;
    }
    m_redo.push_back(std::move(action));
    Invalidate();
    Changed();
    return true;
}

bool WhiteboardCanvas::Redo()
{
    if (m_drawing || m_redo.empty()) {
        return false;
    }
    Action action = std::move(m_redo.back());
    m_redo.pop_back();
    if (action.kind == Action::Kind::AddStroke) {
        m_strokes.push_back(action.stroke);
    } else {
        m_strokes.clear();
    }
    PushUndo(std::move(action));
    Invalidate();
    Changed();
    return true;
}

void WhiteboardCanvas::DrawStrokes(ui::IRender* pRender, float originX,
                                   float originY, float widthScale,
                                   bool includeCurrent) const
{
    ui::IRenderFactory* factory =
        ui::GlobalManager::Instance().GetRenderFactory();
    if (factory == nullptr || pRender == nullptr) {
        return;
    }

    auto drawOne = [&](const Stroke& stroke) {
        if (stroke.points.empty()) {
            return;
        }
        const ui::UiColor color(stroke.color);
        const float width =
            (std::max)(1.0f, stroke.width * widthScale);

        if (stroke.points.size() == 1) {
            const Point& point = stroke.points.front();
            pRender->FillCircle(ui::UiPointF(originX + point.x,
                                             originY + point.y),
                                width / 2.0f, color);
            return;
        }

        std::unique_ptr<ui::IPath> path(factory->CreatePath());
        if (path == nullptr) {
            return;
        }
        if (stroke.points.size() == 2) {
            path->AddLine(originX + stroke.points[0].x,
                          originY + stroke.points[0].y,
                          originX + stroke.points[1].x,
                          originY + stroke.points[1].y);
        } else {
            // Catmull-Rom through the sampled points, emitted as cubic Béziers:
            // the line passes through every sample (so it never lags the
            // pointer) but turns smoothly between them.
            const size_t count = stroke.points.size();
            for (size_t i = 0; i + 1 < count; ++i) {
                const Point& p0 = stroke.points[i];
                const Point& p1 = stroke.points[i + 1];
                const Point& previous =
                    i > 0 ? stroke.points[i - 1] : p0;
                const Point& next =
                    i + 2 < count ? stroke.points[i + 2] : p1;

                const float c1x = p0.x + (p1.x - previous.x) / 6.0f;
                const float c1y = p0.y + (p1.y - previous.y) / 6.0f;
                const float c2x = p1.x - (next.x - p0.x) / 6.0f;
                const float c2y = p1.y - (next.y - p0.y) / 6.0f;
                path->AddBezier(originX + p0.x, originY + p0.y,
                                originX + c1x, originY + c1y,
                                originX + c2x, originY + c2y,
                                originX + p1.x, originY + p1.y);
            }
        }

        std::unique_ptr<ui::IPen> pen(factory->CreatePen(color, width));
        if (pen == nullptr) {
            return;
        }
        pen->SetStartCap(ui::IPen::kRound_Cap);
        pen->SetEndCap(ui::IPen::kRound_Cap);
        pen->SetLineJoin(ui::IPen::kRound_Join);
        pen->SetAntiAlias(true);
        pRender->DrawPath(path.get(), pen.get());
    };

    for (const Stroke& stroke : m_strokes) {
        drawOne(stroke);
    }
    if (includeCurrent && m_drawing) {
        drawOne(m_current);
    }
}

void WhiteboardCanvas::DrawEmptyHint(ui::IRender* pRender,
                                     const ui::UiRect& rc) const
{
    if (pRender == nullptr) {
        return;
    }
    ui::IFont* font = GetIFontById("system_16");
    if (font == nullptr) {
        return;
    }
    ui::DrawStringParam param;
    param.textRect = rc;
    param.dwTextColor = ui::UiColor(kHintColor);
    param.pFont = font;
    param.uFormat = ui::TEXT_HCENTER | ui::TEXT_VCENTER |
                    ui::TEXT_SINGLELINE;
    pRender->DrawString("按住鼠标拖动即可书写或绘画", param);
}

void WhiteboardCanvas::Paint(ui::IRender* pRender, const ui::UiRect& rcPaint)
{
    BaseClass::Paint(pRender, rcPaint);
    if (pRender == nullptr) {
        return;
    }
    const ui::UiRect rc = GetRect();
    if (rc.IsEmpty()) {
        return;
    }

    const float widthScale = Dpi().GetScaleFloat(1.0f);
    const float cornerRadius = Dpi().GetScaleFloat(kCornerRadius);
    const ui::UiRectF rect = ui::UiRectF::MakeFromRect(rc);
    pRender->FillRoundRect(rect, cornerRadius, cornerRadius,
                           ui::UiColor(kPaperColor));

    const int32_t clip =
        pRender->ClipRoundRect(rc, cornerRadius, cornerRadius, true);
    DrawStrokes(pRender, static_cast<float>(rc.left),
                static_cast<float>(rc.top), widthScale, true);
    if (m_strokes.empty() && !m_drawing) {
        DrawEmptyHint(pRender, rc);
    }
    if (clip > 0) {
        pRender->RestoreClip(clip);
    }

    pRender->DrawRoundRect(rect, cornerRadius, cornerRadius,
                           m_surfaceBorder, (std::max)(1.0f, widthScale));
}

bool WhiteboardCanvas::ExportImage(const std::string& path,
                                   std::string& error) const
{
    error.clear();
    const ui::UiRect rc = GetRect();
    if (rc.Width() <= 0 || rc.Height() <= 0) {
        error = "画布尺寸无效";
        return false;
    }
    if (rc.Width() > 8192 || rc.Height() > 8192) {
        error = "画布过大，无法导出";
        return false;
    }

    ui::IRenderFactory* factory =
        ui::GlobalManager::Instance().GetRenderFactory();
    if (factory == nullptr) {
        error = "没有可用的渲染器";
        return false;
    }
    std::unique_ptr<ui::IBitmap> bitmap(factory->CreateBitmap(
        static_cast<uint32_t>(rc.Width()),
        static_cast<uint32_t>(rc.Height()), ui::AlphaType::kPremul));
    if (bitmap == nullptr) {
        error = "无法创建导出位图";
        return false;
    }
    std::unique_ptr<ui::IRender> render =
        factory->CreateBitmapRender(bitmap.get());
    if (render == nullptr) {
        error = "无法创建导出画布";
        return false;
    }

    render->FillRect(ui::UiRectF(0.0f, 0.0f,
                                 static_cast<float>(rc.Width()),
                                 static_cast<float>(rc.Height())),
                     ui::UiColor(kPaperColor));
    // Export is a document, not a screenshot: no rounded corner, border or
    // first-run hint, and the pen width is the saved logical width at 1x.
    DrawStrokes(render.get(), 0.0f, 0.0f, 1.0f, false);

    if (!ui::ImageUtil::SaveBitmapToBmpFile(
            bitmap.get(), ui::FilePath(path))) {
        error = "无法保存图片";
        return false;
    }
    return true;
}

bool WhiteboardCanvas::ButtonDown(const ui::EventArgs& msg)
{
    const bool handled = BaseClass::ButtonDown(msg);
    if (msg.eventType == ui::kEventMouseButtonDown && IsEnabled() &&
        !m_drawing) {
        BeginStroke(msg.ptMouse);
        return true;
    }
    return handled;
}

bool WhiteboardCanvas::MouseMove(const ui::EventArgs& msg)
{
    if (m_drawing && msg.eventType == ui::kEventMouseMove) {
        ExtendStroke(msg.ptMouse);
        return true;
    }
    return BaseClass::MouseMove(msg);
}

bool WhiteboardCanvas::ButtonUp(const ui::EventArgs& msg)
{
    const bool handled = BaseClass::ButtonUp(msg);
    if (m_drawing && msg.eventType == ui::kEventMouseButtonUp) {
        FinishStroke();
    }
    return handled;
}

bool WhiteboardCanvas::OnCaptureChanged(const ui::EventArgs& msg)
{
    // A lost capture is how a drag across the window edge ends in some
    // compositors; finish the stroke there instead of leaving the canvas
    // permanently in "drawing" state.
    if (m_drawing) {
        FinishStroke();
    }
    return BaseClass::OnCaptureChanged(msg);
}

}  // namespace whiteboard
