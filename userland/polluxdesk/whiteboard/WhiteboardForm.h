#pragma once

// PolluxOS 白板 -- a pure-code dui application (no layout XML).
//
// The window itself is only chrome: a toolbar of ordinary dui buttons, a
// status line and the one self-painting canvas that owns the drawing.  The
// board autosaves to ~/.local/share/polluxdesk/whiteboard/board.wbd after the
// drag stops, so closing the window is never a destructive action.

#include "dui/dui.h"

#include "WhiteboardCanvas.h"

#include <cstdint>
#include <string>
#include <vector>

class WhiteboardForm : public ui::WindowImplBase
{
    typedef ui::WindowImplBase BaseClass;

public:
    WhiteboardForm();
    virtual ~WhiteboardForm() override;

    virtual U8String GetSkinFolder() override;
    virtual U8String GetSkinFile() override;
    virtual void GetCreateWindowAttributes(ui::WindowCreateAttributes& attrs)
        override;
    virtual void OnInitWindow() override;
    virtual void OnCloseWindow() override;

    /** Open a specific board file instead of the per-user autosave. */
    void SetDocumentPath(const std::string& path);

private:
    struct Palette
    {
        std::string accent;
        std::string shellBg;
        std::string panelBg;
        std::string panelBorder;
        std::string text;
        std::string mutedText;
        std::string disabledText;
        std::string hover;
        std::string pressed;
        std::string transparent;
    };

    struct ColorChoice
    {
        uint32_t argb = 0;
        std::string name;
        ui::Button* button = nullptr;
    };

    struct WidthChoice
    {
        float width = 4.0f;
        ui::Button* button = nullptr;
    };

    void LoadPalette();
    void BuildUi();
    void BindEvents();
    void StartSaveTimer();
    void StopSaveTimer();
    void UpdateToolUi();
    void UpdateHistoryUi();

    void SelectTool(whiteboard::Tool tool);
    void SelectColor(uint32_t argb);
    void SelectWidth(float width);
    void OnCanvasChanged();
    void OnSaveTick();
    bool SaveDocument();
    void FlushPendingSave();
    void ExportImage();
    void SetStatus(const std::string& text,
                   const std::string& tooltip = std::string());

    ui::Button* AddTextButton(ui::Box* parent, const std::string& name,
                              const std::string& text,
                              const std::string& width,
                              const std::string& tooltip);
    ui::Button* AddColorButton(ui::HBox* parent, uint32_t argb,
                               const std::string& name);
    void StyleTextButton(ui::Button* button, bool active,
                         bool accentText = false) const;
    void StyleColorButton(ui::Button* button, uint32_t argb,
                          bool selected) const;

    Palette m_pal;
    std::string m_documentPath;

    whiteboard::WhiteboardCanvas* m_pCanvas = nullptr;
    ui::Button* m_pPen = nullptr;
    ui::Button* m_pEraser = nullptr;
    ui::Button* m_pUndo = nullptr;
    ui::Button* m_pRedo = nullptr;
    ui::Button* m_pClear = nullptr;
    ui::Button* m_pExport = nullptr;
    ui::Label* m_pHint = nullptr;
    ui::Label* m_pStatus = nullptr;

    std::vector<ColorChoice> m_colors;
    std::vector<WidthChoice> m_widths;
    uint32_t m_color = 0xFF1D1D1F;
    float m_width = 6.0f;

    bool m_dirty = false;
    size_t m_saveTimerId = 0;
};
