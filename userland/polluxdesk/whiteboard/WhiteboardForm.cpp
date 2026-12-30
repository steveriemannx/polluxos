#include "WhiteboardForm.h"

#include "PolluxSettings.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <utility>
#include <unistd.h>

namespace
{

struct SwatchDef
{
    const char* name;
    uint32_t argb;
};

const SwatchDef kSwatches[] = {
    { "墨黑", 0xFF1D1D1F },
    { "红色", 0xFFFF3B30 },
    { "橙色", 0xFFFF9500 },
    { "黄色", 0xFFFFCC00 },
    { "绿色", 0xFF34C759 },
    { "蓝色", 0xFF007AFF },
    { "紫色", 0xFFAF52DE },
    { "灰色", 0xFF8E8E93 },
};

struct WidthDef
{
    const char* label;
    float width;
};

const WidthDef kWidths[] = {
    { "细", 3.0f },
    { "中", 6.0f },
    { "粗", 10.0f },
};

const char* kTransparent = "#00000000";
const char* kWhite = "#FFFFFFFF";
const int kButtonHeight = 34;
const int kButtonRadius = 9;
const int kSwatchSize = 28;
const int kSaveIntervalMs = 350;

uint32_t MixRgb(uint32_t color, uint32_t with, float amount)
{
    const float t = (std::max)(0.0f, (std::min)(1.0f, amount));
    const uint8_t a = static_cast<uint8_t>((color >> 24) & 0xFF);
    const uint8_t r = static_cast<uint8_t>((color >> 16) & 0xFF);
    const uint8_t g = static_cast<uint8_t>((color >> 8) & 0xFF);
    const uint8_t b = static_cast<uint8_t>(color & 0xFF);
    const uint8_t withR = static_cast<uint8_t>((with >> 16) & 0xFF);
    const uint8_t withG = static_cast<uint8_t>((with >> 8) & 0xFF);
    const uint8_t withB = static_cast<uint8_t>(with & 0xFF);
    auto blend = [t](uint8_t from, uint8_t to) {
        return static_cast<uint8_t>(
            from + static_cast<float>(to - from) * t + 0.5f);
    };
    return (static_cast<uint32_t>(a) << 24) |
           (static_cast<uint32_t>(blend(r, withR)) << 16) |
           (static_cast<uint32_t>(blend(g, withG)) << 8) |
           static_cast<uint32_t>(blend(b, withB));
}

std::string TimeOfDay()
{
    std::time_t now = std::time(nullptr);
    struct tm local;
    if (::localtime_r(&now, &local) == nullptr) {
        return "";
    }
    char buffer[16];
    std::strftime(buffer, sizeof(buffer), "%H:%M", &local);
    return std::string(buffer);
}

std::string FileStamp()
{
    std::time_t now = std::time(nullptr);
    struct tm local;
    if (::localtime_r(&now, &local) == nullptr) {
        return "board";
    }
    char buffer[32];
    std::strftime(buffer, sizeof(buffer), "%Y%m%d-%H%M%S", &local);
    return std::string(buffer);
}

std::string ParentDirectory(const std::string& path)
{
    const size_t slash = path.find_last_of('/');
    if (slash == std::string::npos) {
        return std::string();
    }
    if (slash == 0) {
        return "/";
    }
    return path.substr(0, slash);
}

std::string BaseName(const std::string& path)
{
    const size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

std::string DefaultDocumentPath()
{
    return pollux::HomeDir() +
           "/.local/share/polluxdesk/whiteboard/board.wbd";
}

std::string ExportPath()
{
    const std::string desktop = pollux::HomeDir() + "/Desktop";
    pollux::MkdirP(desktop);
    const std::string stem =
        desktop + "/whiteboard-" + FileStamp();
    for (int index = 0; index < 1000; ++index) {
        const std::string path =
            stem + (index == 0 ? std::string() : "-" + std::to_string(index)) +
            ".bmp";
        if (::access(path.c_str(), F_OK) != 0) {
            return path;
        }
    }
    return stem + ".bmp";
}

}  // namespace

WhiteboardForm::WhiteboardForm() = default;

WhiteboardForm::~WhiteboardForm()
{
    StopSaveTimer();
}

U8String WhiteboardForm::GetSkinFolder()
{
    return "";
}

U8String WhiteboardForm::GetSkinFile()
{
    // Pure code mode: no layout XML is loaded.
    return "";
}

void WhiteboardForm::GetCreateWindowAttributes(
    ui::WindowCreateAttributes& attrs)
{
    attrs.m_bInitSizeDefined = true;
    attrs.m_szInitSize.cx = 1180;
    attrs.m_szInitSize.cy = 780;
    attrs.m_bShadowAttached = false;
    attrs.m_bShadowAttachedDefined = true;
    attrs.m_bIsLayeredWindow = true;
    attrs.m_bIsLayeredWindowDefined = true;
    // No caption and no resize border: the compositor draws the title bar and
    // the traffic lights above this surface.
    attrs.m_rcCaption = ui::UiRect(0, 0, 0, 0);
    attrs.m_bCaptionDefined = true;
    attrs.m_rcSizeBox = ui::UiRect(0, 0, 0, 0);
    attrs.m_bSizeBoxDefined = true;
    BaseClass::GetCreateWindowAttributes(attrs);
}

void WhiteboardForm::SetDocumentPath(const std::string& path)
{
    m_documentPath = path;
}

void WhiteboardForm::LoadPalette()
{
    const pollux::Settings settings = pollux::Load();
    const bool dark = pollux::IsDark(settings);
    m_pal.accent = pollux::AccentHex(settings);
    m_pal.transparent = kTransparent;
    if (dark) {
        m_pal.shellBg = "#FF17181C";
        m_pal.panelBg = "#FF24252B";
        m_pal.panelBorder = "#FF3A3C44";
        m_pal.text = "#FFF2F2F7";
        m_pal.mutedText = "#FFA1A4AD";
        m_pal.disabledText = "#FF5F626B";
        m_pal.hover = "#FF33353D";
        m_pal.pressed = "#FF3F424C";
    } else {
        m_pal.shellBg = "#FFF1F2F6";
        m_pal.panelBg = "#FFFFFFFF";
        m_pal.panelBorder = "#FFE1E4EB";
        m_pal.text = "#FF1D1D1F";
        m_pal.mutedText = "#FF6E6E73";
        m_pal.disabledText = "#FFB0B3BA";
        m_pal.hover = "#FFEDF0F5";
        m_pal.pressed = "#FFE2E6EE";
    }
}

void WhiteboardForm::StyleTextButton(ui::Button* button, bool active,
                                     bool accentText) const
{
    if (button == nullptr) {
        return;
    }
    const std::string activeText = kWhite;
    const std::string idleText =
        accentText ? m_pal.accent : m_pal.text;
    const std::string normalBg = active ? m_pal.accent : m_pal.transparent;
    const std::string hotBg = active ? m_pal.accent : m_pal.hover;
    const std::string pushedBg = active ? m_pal.accent : m_pal.pressed;

    button->SetStateColor(ui::kControlStateNormal, normalBg);
    button->SetStateColor(ui::kControlStateHot, hotBg);
    button->SetStateColor(ui::kControlStatePushed, pushedBg);
    button->SetStateColor(ui::kControlStateDisabled, m_pal.transparent);
    button->SetStateTextColor(ui::kControlStateNormal,
                              active ? activeText : idleText);
    button->SetStateTextColor(ui::kControlStateHot,
                              active ? activeText : idleText);
    button->SetStateTextColor(ui::kControlStatePushed,
                              active ? activeText : idleText);
    button->SetStateTextColor(ui::kControlStateDisabled, m_pal.disabledText);
    for (ui::ControlStateType state :
         { ui::kControlStateNormal, ui::kControlStateHot,
           ui::kControlStatePushed, ui::kControlStateDisabled }) {
        button->SetStateColorRound(state,
                                   ui::UiSize(kButtonRadius, kButtonRadius),
                                   false);
    }
    button->SetAttribute("border_round", "9,9");
    button->SetBorderSize(ui::UiRectF(0, 0, 0, 0), false);
    button->SetBorderColor(m_pal.transparent);
}

void WhiteboardForm::StyleColorButton(ui::Button* button, uint32_t argb,
                                      bool selected) const
{
    if (button == nullptr) {
        return;
    }
    const std::string normal = whiteboard::ColorString(argb);
    const std::string hot =
        whiteboard::ColorString(MixRgb(argb, 0xFFFFFFFF, 0.18f));
    const std::string pushed =
        whiteboard::ColorString(MixRgb(argb, 0xFFFFFFFF, 0.08f));

    button->SetStateColor(ui::kControlStateNormal, normal);
    button->SetStateColor(ui::kControlStateHot, hot);
    button->SetStateColor(ui::kControlStatePushed, pushed);
    button->SetStateColor(ui::kControlStateDisabled, normal);
    for (ui::ControlStateType state :
         { ui::kControlStateNormal, ui::kControlStateHot,
           ui::kControlStatePushed, ui::kControlStateDisabled }) {
        button->SetStateColorRound(state,
                                   ui::UiSize(kSwatchSize / 2, kSwatchSize / 2),
                                   false);
    }
    button->SetAttribute("border_round", "14,14");
    button->SetBorderSize(ui::UiRectF(2, 2, 2, 2), false);
    button->SetBorderColor(selected ? m_pal.accent : m_pal.transparent);
}

ui::Button* WhiteboardForm::AddTextButton(ui::Box* parent,
                                          const std::string& name,
                                          const std::string& text,
                                          const std::string& width,
                                          const std::string& tooltip)
{
    ui::Button* button = new ui::Button(this);
    button->SetName(name);
    button->SetText(text);
    button->SetAttribute("font", "system_14");
    button->SetAttribute("width", width);
    button->SetAttribute("height", std::to_string(kButtonHeight));
    button->SetAttribute("valign", "center");
    button->SetCursorType(ui::CursorType::kCursorHand);
    button->SetShowFocusedRect(false);
    if (!tooltip.empty()) {
        button->SetToolTipText(tooltip);
    }
    StyleTextButton(button, false);
    parent->AddItem(button);
    return button;
}

ui::Button* WhiteboardForm::AddColorButton(ui::HBox* parent, uint32_t argb,
                                           const std::string& name)
{
    ui::Button* button = new ui::Button(this);
    button->SetText("");
    button->SetAttribute("width", std::to_string(kSwatchSize));
    button->SetAttribute("height", std::to_string(kSwatchSize));
    button->SetAttribute("valign", "center");
    button->SetCursorType(ui::CursorType::kCursorHand);
    button->SetShowFocusedRect(false);
    button->SetToolTipText(name);
    StyleColorButton(button, argb, false);
    parent->AddItem(button);
    return button;
}

void WhiteboardForm::BuildUi()
{
    ui::VBox* pRoot = new ui::VBox(this);
    pRoot->SetName("whiteboard_root");
    pRoot->SetAttribute("width", "stretch");
    pRoot->SetAttribute("height", "stretch");
    pRoot->SetAttribute("padding", "14,12,14,12");
    pRoot->SetBkColor(m_pal.shellBg);

    ui::HBox* pBar = new ui::HBox(this);
    pBar->SetName("whiteboard_toolbar");
    pBar->SetAttribute("width", "stretch");
    pBar->SetAttribute("height", "58");
    pBar->SetAttribute("padding", "14,0,14,0");
    pBar->SetAttribute("child_valign", "center");
    pBar->SetAttribute("child_margin_x", "4");
    pBar->SetBkColor(m_pal.panelBg);
    pBar->SetBorderColor(m_pal.panelBorder);
    pBar->SetAttribute("border_size", "1");
    pBar->SetAttribute("border_round", "14,14");
    pBar->SetStateColorRound(ui::kControlStateNormal, ui::UiSize(14, 14),
                             false);
    pRoot->AddItem(pBar);

    auto addSeparator = [this, pBar]() {
        ui::Control* separator = new ui::Control(this);
        separator->SetAttribute("width", "1");
        separator->SetAttribute("height", "26");
        separator->SetAttribute("margin", "4,0,4,0");
        separator->SetAttribute("valign", "center");
        separator->SetBkColor(m_pal.panelBorder);
        separator->SetMouseEnabled(false);
        pBar->AddItem(separator);
    };

    m_pPen = AddTextButton(pBar, "whiteboard_pen", "画笔", "62", "画笔 (B)");
    m_pEraser = AddTextButton(pBar, "whiteboard_eraser", "橡皮", "62",
                              "橡皮 (E)");
    addSeparator();

    ui::HBox* pColors = new ui::HBox(this);
    pColors->SetAttribute("width", "auto");
    pColors->SetAttribute("height", "34");
    pColors->SetAttribute("valign", "center");
    pColors->SetAttribute("child_valign", "center");
    pColors->SetAttribute("child_margin_x", "6");
    m_colors.reserve(sizeof(kSwatches) / sizeof(kSwatches[0]));
    for (const SwatchDef& swatch : kSwatches) {
        ColorChoice choice;
        choice.argb = swatch.argb;
        choice.name = swatch.name;
        choice.button = AddColorButton(pColors, swatch.argb, swatch.name);
        m_colors.push_back(choice);
    }
    pBar->AddItem(pColors);
    addSeparator();

    ui::HBox* pWidths = new ui::HBox(this);
    pWidths->SetAttribute("width", "auto");
    pWidths->SetAttribute("height", "34");
    pWidths->SetAttribute("valign", "center");
    pWidths->SetAttribute("child_valign", "center");
    pWidths->SetAttribute("child_margin_x", "4");
    for (const WidthDef& width : kWidths) {
        ui::Button* button =
            AddTextButton(pWidths, "whiteboard_width", width.label, "42",
                          "笔画粗细");
        WidthChoice choice;
        choice.width = width.width;
        choice.button = button;
        m_widths.push_back(choice);
    }
    pBar->AddItem(pWidths);

    ui::Control* pSpacer = new ui::Control(this);
    pSpacer->SetAttribute("width", "stretch");
    pSpacer->SetAttribute("height", "1");
    pSpacer->SetAttribute("valign", "center");
    pSpacer->SetMouseEnabled(false);
    pBar->AddItem(pSpacer);

    m_pUndo = AddTextButton(pBar, "whiteboard_undo", "撤销", "58",
                            "撤销 (Ctrl+Z)");
    m_pRedo = AddTextButton(pBar, "whiteboard_redo", "重做", "58",
                            "重做 (Ctrl+Shift+Z)");
    m_pClear = AddTextButton(pBar, "whiteboard_clear", "清空", "58",
                             "清空画布（可撤销）");
    m_pExport = AddTextButton(pBar, "whiteboard_export", "导出", "62",
                              "导出为 BMP 图片 (Ctrl+E)");
    StyleTextButton(m_pExport, false, true);

    m_pCanvas = new whiteboard::WhiteboardCanvas(this);
    m_pCanvas->SetName("whiteboard_canvas");
    m_pCanvas->SetAttribute("margin", "0,10,0,0");
    uint32_t borderArgb = 0;
    if (whiteboard::ParseColor(m_pal.panelBorder, borderArgb)) {
        m_pCanvas->SetSurfaceBorder(ui::UiColor(borderArgb));
    }
    pRoot->AddItem(m_pCanvas);

    ui::HBox* pStatusBar = new ui::HBox(this);
    pStatusBar->SetName("whiteboard_status_bar");
    pStatusBar->SetAttribute("width", "stretch");
    pStatusBar->SetAttribute("height", "22");
    pStatusBar->SetAttribute("margin", "0,6,0,0");
    pStatusBar->SetAttribute("padding", "4,0,4,0");
    pStatusBar->SetAttribute("child_valign", "center");

    m_pHint = new ui::Label(this);
    m_pHint->SetName("whiteboard_hint");
    m_pHint->SetAttribute("width", "stretch");
    m_pHint->SetAttribute("height", "18");
    m_pHint->SetAttribute("font", "system_12");
    m_pHint->SetAttribute("text_color", m_pal.mutedText);
    m_pHint->SetAttribute("text_align", "left,vcenter");
    m_pHint->SetAttribute("valign", "center");
    m_pHint->SetText(
        "Ctrl+Z 撤销 · Ctrl+Shift+Z 重做 · B 画笔 · E 橡皮");
    m_pHint->SetMouseEnabled(false);
    pStatusBar->AddItem(m_pHint);

    m_pStatus = new ui::Label(this);
    m_pStatus->SetName("whiteboard_status");
    m_pStatus->SetAttribute("width", "390");
    m_pStatus->SetAttribute("height", "18");
    m_pStatus->SetAttribute("font", "system_12");
    m_pStatus->SetAttribute("text_color", m_pal.mutedText);
    m_pStatus->SetAttribute("text_align", "right,vcenter");
    m_pStatus->SetAttribute("valign", "center");
    m_pStatus->SetMouseEnabled(false);
    pStatusBar->AddItem(m_pStatus);

    pRoot->AddItem(pStatusBar);
    AttachBox(pRoot);
}

void WhiteboardForm::BindEvents()
{
    if (m_pCanvas == nullptr) {
        return;
    }
    m_pCanvas->SetChangeHandler([this]() { OnCanvasChanged(); });

    m_pPen->AttachClick([this](const ui::EventArgs&) {
        SelectTool(whiteboard::Tool::Pen);
        return true;
    });
    m_pEraser->AttachClick([this](const ui::EventArgs&) {
        SelectTool(whiteboard::Tool::Eraser);
        return true;
    });
    for (const ColorChoice& choice : m_colors) {
        const uint32_t argb = choice.argb;
        choice.button->AttachClick([this, argb](const ui::EventArgs&) {
            SelectColor(argb);
            return true;
        });
    }
    for (const WidthChoice& choice : m_widths) {
        const float width = choice.width;
        choice.button->AttachClick([this, width](const ui::EventArgs&) {
            SelectWidth(width);
            return true;
        });
    }
    m_pUndo->AttachClick([this](const ui::EventArgs&) {
        if (m_pCanvas != nullptr) {
            m_pCanvas->Undo();
        }
        return true;
    });
    m_pRedo->AttachClick([this](const ui::EventArgs&) {
        if (m_pCanvas != nullptr) {
            m_pCanvas->Redo();
        }
        return true;
    });
    m_pClear->AttachClick([this](const ui::EventArgs&) {
        if (m_pCanvas != nullptr) {
            m_pCanvas->Clear();
        }
        return true;
    });
    m_pExport->AttachClick([this](const ui::EventArgs&) {
        ExportImage();
        return true;
    });

    AttachWindowKeyDownMsg([this](const ui::EventArgs& args) {
        const bool control = (args.modifierKey & ui::kControl) != 0;
        const bool shift = (args.modifierKey & ui::kShift) != 0;
        if (control) {
            if (args.vkCode == ui::kVK_Z) {
                if (m_pCanvas != nullptr) {
                    if (shift) {
                        m_pCanvas->Redo();
                    } else {
                        m_pCanvas->Undo();
                    }
                }
                return true;
            }
            if (args.vkCode == ui::kVK_Y) {
                if (m_pCanvas != nullptr) {
                    m_pCanvas->Redo();
                }
                return true;
            }
            if (args.vkCode == ui::kVK_S) {
                SaveDocument();
                return true;
            }
            if (args.vkCode == ui::kVK_E) {
                ExportImage();
                return true;
            }
            return false;
        }
        if (shift) {
            return false;
        }
        if (args.vkCode == ui::kVK_B) {
            SelectTool(whiteboard::Tool::Pen);
            return true;
        }
        if (args.vkCode == ui::kVK_E) {
            SelectTool(whiteboard::Tool::Eraser);
            return true;
        }
        return false;
    });
}

void WhiteboardForm::OnInitWindow()
{
    SetShadowAttached(false);
    pollux::ApplySavedTimezone();

    if (m_documentPath.empty()) {
        m_documentPath = DefaultDocumentPath();
    }
    LoadPalette();

    std::vector<whiteboard::Stroke> strokes;
    std::string loadError;
    const whiteboard::LoadStatus loadStatus =
        whiteboard::Load(m_documentPath, strokes, loadError);

    BuildUi();
    BaseClass::OnInitWindow();
    BindEvents();

    m_pCanvas->SetDocument(std::move(strokes));
    m_pCanvas->SetColor(ui::UiColor(m_color));
    m_pCanvas->SetWidth(m_width);
    SelectTool(whiteboard::Tool::Pen);
    UpdateToolUi();
    UpdateHistoryUi();

    if (loadStatus == whiteboard::LoadStatus::Invalid) {
        SetStatus("上一份白板存档无法读取，已打开空白画布", loadError);
    } else if (loadStatus == whiteboard::LoadStatus::Ok &&
               !m_pCanvas->Strokes().empty()) {
        SetStatus("已恢复上次的白板 · " +
                      std::to_string(m_pCanvas->Strokes().size()) + " 笔",
                  m_documentPath);
    } else {
        SetStatus("空白画布 · 绘图会自动保存", m_documentPath);
    }

    StartSaveTimer();
}

void WhiteboardForm::OnCloseWindow()
{
    StopSaveTimer();
    FlushPendingSave();
    BaseClass::OnCloseWindow();
}

void WhiteboardForm::StartSaveTimer()
{
    if (m_saveTimerId != 0) {
        return;
    }
    constexpr int32_t kRepeatForSession = 0x7FFFFFFF;
    m_saveTimerId = ui::GlobalManager::Instance().Timer().AddTimer(
        GetWeakFlag(), [this]() { OnSaveTick(); }, kSaveIntervalMs,
        kRepeatForSession);
}

void WhiteboardForm::StopSaveTimer()
{
    if (m_saveTimerId == 0) {
        return;
    }
    ui::GlobalManager::Instance().Timer().RemoveTimer(m_saveTimerId);
    m_saveTimerId = 0;
}

void WhiteboardForm::UpdateToolUi()
{
    if (m_pCanvas == nullptr) {
        return;
    }
    const bool pen = m_pCanvas->GetTool() == whiteboard::Tool::Pen;
    StyleTextButton(m_pPen, pen);
    StyleTextButton(m_pEraser, !pen);
    for (const ColorChoice& choice : m_colors) {
        StyleColorButton(choice.button, choice.argb,
                         choice.argb == m_color);
    }
    for (const WidthChoice& choice : m_widths) {
        StyleTextButton(choice.button,
                        std::fabs(choice.width - m_width) < 0.01f);
    }
}

void WhiteboardForm::UpdateHistoryUi()
{
    if (m_pCanvas == nullptr) {
        return;
    }
    const bool canUndo = m_pCanvas->CanUndo();
    const bool canRedo = m_pCanvas->CanRedo();
    const bool hasInk = !m_pCanvas->Strokes().empty();
    if (m_pUndo != nullptr) {
        m_pUndo->SetEnabled(canUndo);
    }
    if (m_pRedo != nullptr) {
        m_pRedo->SetEnabled(canRedo);
    }
    if (m_pClear != nullptr) {
        m_pClear->SetEnabled(hasInk);
    }
    if (m_pExport != nullptr) {
        m_pExport->SetEnabled(hasInk);
    }
}

void WhiteboardForm::SelectTool(whiteboard::Tool tool)
{
    if (m_pCanvas == nullptr) {
        return;
    }
    m_pCanvas->SetTool(tool);
    UpdateToolUi();
}

void WhiteboardForm::SelectColor(uint32_t argb)
{
    if (m_pCanvas == nullptr) {
        return;
    }
    m_color = argb;
    m_pCanvas->SetColor(ui::UiColor(argb));
    // Picking a colour while holding the eraser is a request to draw with it.
    m_pCanvas->SetTool(whiteboard::Tool::Pen);
    UpdateToolUi();
}

void WhiteboardForm::SelectWidth(float width)
{
    if (m_pCanvas == nullptr) {
        return;
    }
    m_width = width;
    m_pCanvas->SetWidth(width);
    UpdateToolUi();
}

void WhiteboardForm::OnCanvasChanged()
{
    m_dirty = true;
    UpdateHistoryUi();
    SetStatus("正在保存…", m_documentPath);
}

void WhiteboardForm::OnSaveTick()
{
    if (m_dirty) {
        SaveDocument();
    }
}

bool WhiteboardForm::SaveDocument()
{
    if (m_pCanvas == nullptr || m_documentPath.empty()) {
        return false;
    }
    const std::string directory = ParentDirectory(m_documentPath);
    if (!directory.empty()) {
        pollux::MkdirP(directory);
    }
    std::string error;
    if (!whiteboard::Save(m_documentPath, m_pCanvas->Strokes(), error)) {
        SetStatus("自动保存失败", error);
        return false;
    }
    m_dirty = false;
    SetStatus("已自动保存 · " +
                  std::to_string(m_pCanvas->Strokes().size()) + " 笔 · " +
                  TimeOfDay(),
              m_documentPath);
    return true;
}

void WhiteboardForm::FlushPendingSave()
{
    if (m_dirty && m_pCanvas != nullptr) {
        SaveDocument();
    }
}

void WhiteboardForm::ExportImage()
{
    if (m_pCanvas == nullptr) {
        return;
    }
    if (m_pCanvas->Strokes().empty()) {
        SetStatus("画布是空的，没有可导出的内容");
        return;
    }
    FlushPendingSave();

    const std::string path = ExportPath();
    std::string error;
    if (!m_pCanvas->ExportImage(path, error)) {
        SetStatus("导出失败", error);
        return;
    }
    SetStatus("已导出 " + BaseName(path), path);
}

void WhiteboardForm::SetStatus(const std::string& text,
                               const std::string& tooltip)
{
    if (m_pStatus == nullptr) {
        return;
    }
    m_pStatus->SetText(text);
    m_pStatus->SetToolTipText(tooltip.empty() ? text : tooltip);
}
