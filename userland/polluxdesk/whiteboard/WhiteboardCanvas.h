#pragma once

// The canvas is the whiteboard's one control that paints itself.
//
// Everything else in the window is an ordinary dui button or label.  This
// control owns the strokes, the current gesture and the undo/redo stacks,
// because those all have to be updated at pointer speed and repainted without
// rebuilding a control tree on every mouse move.

#include "dui/dui.h"

#include "WhiteboardDocument.h"

#include <functional>
#include <string>
#include <vector>

namespace whiteboard
{

class WhiteboardCanvas : public ui::Control
{
    typedef ui::Control BaseClass;

public:
    explicit WhiteboardCanvas(ui::Window* pWindow);
    virtual ~WhiteboardCanvas() override = default;

    /** Replace the board, e.g. with the autosave loaded at startup. */
    void SetDocument(std::vector<Stroke> strokes);
    const std::vector<Stroke>& Strokes() const { return m_strokes; }

    void SetTool(Tool tool);
    Tool GetTool() const { return m_tool; }
    void SetColor(ui::UiColor color);
    void SetWidth(float width);
    void SetSurfaceBorder(ui::UiColor color);

    /** Clear the page as an undoable action.  Returns false for an empty
     *  board, so a repeated click does not pile up no-op history entries. */
    bool Clear();
    bool Undo();
    bool Redo();
    bool CanUndo() const { return !m_undo.empty() && !m_drawing; }
    bool CanRedo() const { return !m_redo.empty() && !m_drawing; }

    /** Called after every finished stroke, clear, undo or redo -- exactly the
     *  points at which the document on disk should be replaced. */
    void SetChangeHandler(std::function<void()> handler);

    /** Write the board as a BMP image.  The screen's rounded corners, border
     *  and first-run hint are not part of the document and are not exported. */
    bool ExportImage(const std::string& path, std::string& error) const;

    virtual void Paint(ui::IRender* pRender, const ui::UiRect& rcPaint) override;

protected:
    virtual bool ButtonDown(const ui::EventArgs& msg) override;
    virtual bool MouseMove(const ui::EventArgs& msg) override;
    virtual bool ButtonUp(const ui::EventArgs& msg) override;
    virtual bool OnCaptureChanged(const ui::EventArgs& msg) override;

private:
    struct Action
    {
        enum class Kind
        {
            AddStroke,
            Clear,
        };
        Kind kind = Kind::AddStroke;
        Stroke stroke;
        std::vector<Stroke> cleared;
    };

    static constexpr size_t kMaxHistory = 256;

    ui::UiPointF LocalPoint(const ui::UiPoint& point) const;
    void BeginStroke(const ui::UiPoint& point);
    void ExtendStroke(const ui::UiPoint& point);
    void FinishStroke();
    void PushUndo(Action action);
    void Changed();
    void DrawStrokes(ui::IRender* pRender, float originX, float originY,
                     float widthScale, bool includeCurrent) const;
    void DrawEmptyHint(ui::IRender* pRender, const ui::UiRect& rc) const;

    std::vector<Stroke> m_strokes;
    std::vector<Action> m_undo;
    std::vector<Action> m_redo;
    std::function<void()> m_onChanged;

    Tool m_tool = Tool::Pen;
    ui::UiColor m_color = ui::UiColor(0xFF1D1D1F);
    float m_width = 6.0f;
    ui::UiColor m_surfaceBorder = ui::UiColor(0xFFDDE1E9);

    bool m_drawing = false;
    Stroke m_current;
};

}  // namespace whiteboard
