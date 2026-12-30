#include "SpotFixForm.h"

#include "PolluxI18n.h"
#include "PolluxSettings.h"

#include <memory>
#include <cstdio>
#include <functional>
#include <string>
#include <utility>

namespace {

// A Slider whose first click only selects it.  Dui's stock Slider jumps to
// the clicked track position on mouse-down, which is exactly what we must not
// do when the user is only choosing which row to adjust.  Once selected the
// base Slider handles later clicks/drags normally.
class SpotFixSlider : public ui::Slider
{
public:
    explicit SpotFixSlider(ui::Window* window) : ui::Slider(window) {}

    void SetOnSelect(std::function<void()> callback)
    {
        m_onSelect = std::move(callback);
    }

    void SetSelected(bool selected) { m_selected = selected; }

    void HandleEvent(const ui::EventArgs& msg) override
    {
        const bool press = msg.eventType == ui::kEventMouseButtonDown ||
                           msg.eventType == ui::kEventMouseDoubleClick;
        if (press && !m_selected) {
            if (m_onSelect) {
                m_onSelect();
            }
            return;   // select only; do not move the slider value
        }
        ui::Slider::HandleEvent(msg);
    }

private:
    bool m_selected = false;
    std::function<void()> m_onSelect;
};

}  // namespace

SpotFixForm::SpotFixForm()
{
}

SpotFixForm::~SpotFixForm()
{
}

U8String SpotFixForm::GetSkinFolder()
{
    return "";
}

U8String SpotFixForm::GetSkinFile()
{
    return "";
}

void SpotFixForm::GetCreateWindowAttributes(ui::WindowCreateAttributes& attrs)
{
    attrs.m_bInitSizeDefined = true;
    attrs.m_szInitSize.cx = 760;
    attrs.m_szInitSize.cy = 480;
    attrs.m_bShadowAttached = false;
    attrs.m_bShadowAttachedDefined = true;
    attrs.m_bIsLayeredWindow = true;
    attrs.m_bIsLayeredWindowDefined = true;
    attrs.m_rcCaption = ui::UiRect(0, 0, 0, 0);
    attrs.m_bCaptionDefined = true;
    attrs.m_rcSizeBox = ui::UiRect(0, 0, 0, 0);
    attrs.m_bSizeBoxDefined = true;
    BaseClass::GetCreateWindowAttributes(attrs);
}

void SpotFixForm::OnInitWindow()
{
    SetShadowAttached(false);
    pollux::ApplyLanguage();

    // Opening this dedicated repair app is the request to use the mask.
    // Turning it on here means the very first frame already shows the real
    // circular dimmer (not just the preview) and avoids the old "switch is
    // off so nothing is visible" trap.
    pollux::SaveKey(pollux::kKeySpotFixEnabled, "1");
    pollux::NotifyCompositor();

    BuildUi();
    BaseClass::OnInitWindow();
}

void SpotFixForm::BuildPalette()
{
    const pollux::Settings settings = pollux::Load();
    const bool dark = pollux::IsDark(settings);
    m_pal.accent = pollux::AccentHex(settings);
    if (dark) {
        m_pal.windowBg    = "#FF1E1E1F";
        m_pal.sidebarBg   = "#FF252527";
        m_pal.cardBg      = "#FF2C2C2E";
        m_pal.cardBorder  = "#FF3A3A3C";
        m_pal.text        = "#FFF5F5F7";
        m_pal.hint        = "#FF98989D";
        m_pal.accentSoft  = "#33" + m_pal.accent.substr(3);
        m_pal.selection   = "#FF3A3A3C";
        m_pal.fieldBg     = "#FF3A3A3C";
        m_pal.danger      = "#FFFF6961";
    } else {
        m_pal.windowBg    = "#FFF5F5F7";
        m_pal.sidebarBg   = "#FFEFEFF2";
        m_pal.cardBg      = "#FFFFFFFF";
        m_pal.cardBorder  = "#FFE2E2E7";
        m_pal.text        = "#FF1D1D1F";
        m_pal.hint        = "#FF6E6E73";
        m_pal.accentSoft  = "#1A" + m_pal.accent.substr(3);
        m_pal.selection   = "#FFE3E3E8";
        m_pal.fieldBg     = "#FFF2F2F7";
        m_pal.danger      = "#FFD70015";
    }
}

std::unique_ptr<ui::Label> SpotFixForm::MakeLabel(const char* text, const char* font,
                                                    const char* color)
{
    auto labelOwner = std::make_unique<ui::Label>(this);
    ui::Label* label = labelOwner.get();
    label->SetText(U8String(text));
    label->SetAttribute("font", font);
    label->SetStateTextColor(ui::kControlStateNormal, color);
    label->SetAttribute("text_align", "left,vcenter");
    label->SetAttribute("valign", "center");
    label->SetMouseEnabled(false);
    return labelOwner;
}

ui::Label* SpotFixForm::AddTitle(ui::VBox* panel, const char* text)
{
    auto titleOwner = std::make_unique<ui::Label>(this);
    ui::Label* title = titleOwner.get();
    title->SetText(U8String(pollux::T(text)));
    title->SetAttribute("font", "system_bold_22");
    title->SetStateTextColor(ui::kControlStateNormal, m_pal.text);
    title->SetAttribute("height", "40");
    title->SetAttribute("text_align", "left,vcenter");
    title->SetMouseEnabled(false);
    panel->AddOwnedItem(std::move(titleOwner));
    return title;
}

ui::VBox* SpotFixForm::AddCard(ui::VBox* panel)
{
    auto cardOwner = std::make_unique<ui::VBox>(this);
    ui::VBox* card = cardOwner.get();
    card->SetBkColor(m_pal.cardBg);
    card->SetAttribute("height", "auto");
    card->SetBorderColor(m_pal.cardBorder);
    card->SetAttribute("border_size", "1");
    card->SetAttribute("border_round", "12,12");
    card->SetStateColorRound(ui::kControlStateNormal, ui::UiSize(12, 12), false);
    card->SetAttribute("padding", "16,4,16,4");
    card->SetAttribute("margin", "0,10,0,0");
    panel->AddOwnedItem(std::move(cardOwner));
    return card;
}

void SpotFixForm::AddDivider(ui::VBox* card)
{
    auto lineOwner = std::make_unique<ui::Control>(this);
    ui::Control* line = lineOwner.get();
    line->SetBkColor(m_pal.cardBorder);
    line->SetAttribute("height", "1");
    line->SetAttribute("width", "stretch");
    line->SetMouseEnabled(false);
    card->AddOwnedItem(std::move(lineOwner));
}

ui::Label* SpotFixForm::AddNote(ui::VBox* panel, const char* text)
{
    auto noteOwner = std::make_unique<ui::Label>(this);
    ui::Label* note = noteOwner.get();
    note->SetText(U8String(pollux::T(text)));
    note->SetAttribute("font", "system_12");
    note->SetStateTextColor(ui::kControlStateNormal, m_pal.hint);
    // Translated notes are longer than the Chinese ones: let the text wrap and
    // let the label grow instead of clipping at the window edge.
    note->SetAttribute("multi_line", "true");
    note->SetAttribute("width", "stretch");
    note->SetAttribute("height", "auto");
    note->SetAttribute("margin", "4,8,4,0");
    note->SetAttribute("text_align", "left,top");
    note->SetMouseEnabled(false);
    panel->AddOwnedItem(std::move(noteOwner));
    return note;
}

std::unique_ptr<ui::Button> SpotFixForm::MakeAction(const char* text, bool primary)
{
    auto buttonOwner = std::make_unique<ui::Button>(this);
    ui::Button* button = buttonOwner.get();
    button->SetText(U8String(pollux::T(text)));
    button->SetAttribute("font", "system_14");
    button->SetAttribute("text_align", "hcenter,vcenter");
    button->SetAttribute("valign", "center");
    button->SetAttribute("height", "32");
    button->SetAttribute("width", "auto");
    button->SetAttribute("text_padding", "16,0,16,0");
    button->SetAttribute("margin", "0,2,0,2");
    button->SetAttribute("border_round", "8,8");
    button->SetStateColorRound(ui::kControlStateNormal, ui::UiSize(8, 8), false);
    button->SetStateColorRound(ui::kControlStateHot, ui::UiSize(8, 8), false);
    button->SetAttribute("cursor_type", "hand");
    if (primary) {
        button->SetStateColor(ui::kControlStateNormal, m_pal.accent);
        button->SetStateColor(ui::kControlStateHot, m_pal.accent);
        button->SetStateColor(ui::kControlStatePushed, m_pal.accent);
        button->SetStateTextColor(ui::kControlStateNormal, "#FFFFFFFF");
        button->SetStateTextColor(ui::kControlStateHot, "#FFFFFFFF");
        button->SetStateTextColor(ui::kControlStatePushed, "#FFFFFFFF");
    } else {
        // Keep hover/press the same pale blue.  The old accent-soft color
        // let a dark-blue hot-animation frame show through first.
        const char* const kLightHover = "#FFE5F1FF";
        button->SetStateColor(ui::kControlStateNormal, m_pal.fieldBg);
        button->SetStateColor(ui::kControlStateHot, kLightHover);
        button->SetStateColor(ui::kControlStatePushed, kLightHover);
        button->SetStateTextColor(ui::kControlStateNormal, m_pal.text);
        button->SetStateTextColor(ui::kControlStateHot, m_pal.text);
        button->SetStateTextColor(ui::kControlStatePushed, m_pal.text);
        button->SetStateColorRound(ui::kControlStatePushed,
                                   ui::UiSize(8, 8), false);
    }
    button->SetAttribute("fade_hot", "false");
    return buttonOwner;
}

void SpotFixForm::BuildUi()
{
    BuildPalette();

    auto panelOwner = std::make_unique<ui::VBox>(this);
    ui::VBox* panel = panelOwner.get();
    panel->SetBkColor(m_pal.windowBg);
    panel->SetAttribute("padding", "22,18,22,14");

    pollux::Settings settings = pollux::Load();

    // The compositor and the settings window share this coordinate space.
    // Query the live logical output size instead of baking the Surface's
    // 1368x912 test mode into the sliders.
    int screenW = 1368;
    int screenH = 912;
    const std::string info = pollux::Run(
        "/usr/local/bin/wayland-info 2>/dev/null | grep -m1 logical_width");
    int infoW = 0;
    int infoH = 0;
    if (std::sscanf(info.c_str(), " logical_width: %d, logical_height: %d",
                    &infoW, &infoH) == 2 && infoW > 0 && infoH > 0) {
        screenW = infoW;
        screenH = infoH;
    }

    auto clampInt = [](int value, int lo, int hi) {
        if (value < lo) return lo;
        if (value > hi) return hi;
        return value;
    };
    settings.spotFixX = clampInt(settings.spotFixX, 0, screenW - 1);
    settings.spotFixY = clampInt(settings.spotFixY, 0, screenH - 1);
    int maxDiameter = screenW < screenH ? screenW : screenH;
    if (maxDiameter > pollux::kSpotFixMaxDiameter) {
        maxDiameter = pollux::kSpotFixMaxDiameter;
    }
    if (maxDiameter < pollux::kSpotFixMinDiameter) {
        maxDiameter = pollux::kSpotFixMinDiameter;
    }
    settings.spotFixDiameter = clampInt(settings.spotFixDiameter,
                                        pollux::kSpotFixMinDiameter,
                                        maxDiameter);
    settings.spotFixBrightness = clampInt(settings.spotFixBrightness, 0, 100);

    AddTitle(panel, "亮点修复");

    ui::VBox* card = AddCard(panel);

    auto toggleRowOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* toggleRow = toggleRowOwner.get();
    toggleRow->SetAttribute("width", "stretch");
    toggleRow->SetAttribute("height", "46");
    auto toggleNameOwner = MakeLabel("在屏幕上显示圆形亮度遮罩",
                                      "system_14", m_pal.text.c_str());
    ui::Label* toggleName = toggleNameOwner.get();
    toggleName->SetAttribute("width", "stretch");
    toggleRow->AddOwnedItem(std::move(toggleNameOwner));
    auto toggleOwner = MakeAction(
        settings.spotFixEnabled ? "关闭屏幕上的圆形遮罩"
                                : "开启屏幕上的圆形遮罩");
    ui::Button* toggle = toggleOwner.get();
    toggle->AttachClick([this, toggle](const ui::EventArgs&) {
        const bool enabled = pollux::Load().spotFixEnabled;
        pollux::SaveKey(pollux::kKeySpotFixEnabled, enabled ? "0" : "1");
        pollux::NotifyCompositor();
        toggle->SetText(U8String(enabled ? "开启屏幕上的圆形遮罩"
                                          : "关闭屏幕上的圆形遮罩"));
        return true;
    });
    toggleRow->AddOwnedItem(std::move(toggleOwner));
    card->AddOwnedItem(std::move(toggleRowOwner));
    AddDivider(card);

    auto bodyOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* body = bodyOwner.get();
    body->SetAttribute("width", "stretch");
    body->SetAttribute("height", "212");
    body->SetAttribute("margin", "0,6,0,4");
    card->AddOwnedItem(std::move(bodyOwner));

    auto previewOwner = std::make_unique<ui::Control>(this);
    ui::Control* preview = previewOwner.get();
    preview->SetAttribute("width", "300");
    preview->SetAttribute("height", "200");
    preview->SetAttribute("margin", "0,0,14,0");
    preview->SetBorderColor(m_pal.cardBorder);
    preview->SetAttribute("border_size", "1");
    preview->SetAttribute("border_round", "8,8");
    preview->SetAttribute("cursor_type", "hand");
    body->AddOwnedItem(std::move(previewOwner));

    auto controlsOwner = std::make_unique<ui::VBox>(this);
    ui::VBox* controls = controlsOwner.get();
    controls->SetAttribute("width", "stretch");
    controls->SetAttribute("height", "auto");
    body->AddOwnedItem(std::move(controlsOwner));

    auto makeSlider = [this](int lo, int hi, int value) {
        auto sliderOwner = std::make_unique<SpotFixSlider>(this);
        SpotFixSlider* slider = sliderOwner.get();
        slider->SetClass("slider_horizontal_green");
        slider->SetBkImage(U8String());
        slider->SetAttribute("width", "stretch");
        slider->SetAttribute("height", "24");
        slider->SetAttribute("progress_bar_padding", "0,11,0,11");
        slider->SetAttribute("border_round", "2,2");
        slider->SetAttribute("bkcolor", m_pal.selection);
        slider->SetAttribute("thumb_size", "14,14");
        slider->SetAttribute("progress_color", m_pal.accent);
        slider->SetAttribute("cursor_type", "hand");
        slider->SetMinValue(lo);
        slider->SetMaxValue(hi);
        slider->SetValue(value);
        slider->SetOnSelect([this, slider]() { SelectSlider(slider); });
        return sliderOwner;
    };

    auto makeNudgeButton = [this](const char* text, ui::Slider* slider,
                                  int delta) {
        auto buttonOwner = std::make_unique<ui::Button>(this);
        ui::Button* button = buttonOwner.get();
        button->SetText(U8String(text));
        button->SetAttribute("font", "system_bold_14");
        button->SetAttribute("text_align", "hcenter,vcenter");
        button->SetAttribute("valign", "center");
        button->SetAttribute("height", "22");
        button->SetAttribute("width", "22");
        button->SetAttribute("margin", "2,0,2,0");
        const char* const kLightHover = "#FFE5F1FF";
        button->SetStateColor(ui::kControlStateNormal, m_pal.fieldBg);
        button->SetStateColor(ui::kControlStateHot, kLightHover);
        button->SetStateColor(ui::kControlStatePushed, kLightHover);
        button->SetStateColorRound(ui::kControlStateNormal,
                                   ui::UiSize(6, 6), false);
        button->SetStateColorRound(ui::kControlStateHot,
                                   ui::UiSize(6, 6), false);
        button->SetStateColorRound(ui::kControlStatePushed,
                                   ui::UiSize(6, 6), false);
        button->SetStateTextColor(ui::kControlStateNormal, m_pal.text);
        button->SetStateTextColor(ui::kControlStateHot, m_pal.text);
        button->SetStateTextColor(ui::kControlStatePushed, m_pal.text);
        button->SetAttribute("fade_hot", "false");
        button->SetAttribute("cursor_type", "hand");
        button->SetToolTipText(U8String(delta > 0 ? "加 1" : "减 1"));
        // A fast second press is delivered as kEventMouseDoubleClick instead
        // of another ButtonDown, so handle both.  Every physical press then
        // advances exactly one unit.
        auto step = [this, slider, delta](const ui::EventArgs&) {
            SelectSlider(slider);
            NudgeActiveSlider(delta);
            return true;
        };
        button->AttachButtonDown(step);
        button->AttachEvent(ui::kEventMouseDoubleClick, step, 0);
        return buttonOwner;
    };

    auto addSliderRow = [&](const char* label, int lo, int hi, int value,
                            const char* unit, ui::Slider** outSlider,
                            ui::Label** outValue) {
        auto rowOwner = std::make_unique<ui::HBox>(this);
        ui::HBox* row = rowOwner.get();
        row->SetAttribute("width", "stretch");
        row->SetAttribute("height", "42");
        auto nameOwner = MakeLabel(label, "system_13", m_pal.text.c_str());
        ui::Label* name = nameOwner.get();
        name->SetAttribute("width", "76");
        row->AddOwnedItem(std::move(nameOwner));
        auto sliderOwner = makeSlider(lo, hi, value);
        ui::Slider* slider = sliderOwner.get();
        row->AddOwnedItem(std::move(sliderOwner));
        row->AddOwnedItem(makeNudgeButton("\xE2\x88\x92", slider, -1));
        auto valueLabelOwner = std::make_unique<ui::Label>(this);
        ui::Label* valueLabel = valueLabelOwner.get();
        valueLabel->SetAttribute("font", "system_12");
        valueLabel->SetStateTextColor(ui::kControlStateNormal, m_pal.hint);
        valueLabel->SetAttribute("text_align", "right,vcenter");
        valueLabel->SetAttribute("valign", "center");
        valueLabel->SetAttribute("width", "56");
        valueLabel->SetMouseEnabled(false);
        valueLabel->SetText(
            U8String((std::to_string(value) + unit).c_str()));
        row->AddOwnedItem(std::move(valueLabelOwner));
        row->AddOwnedItem(makeNudgeButton("+", slider, 1));
        controls->AddOwnedItem(std::move(rowOwner));
        *outSlider = slider;
        *outValue = valueLabel;
    };

    ui::Slider* xSlider = nullptr;
    ui::Slider* ySlider = nullptr;
    ui::Slider* diameterSlider = nullptr;
    ui::Slider* brightnessSlider = nullptr;
    ui::Label* xValue = nullptr;
    ui::Label* yValue = nullptr;
    ui::Label* diameterValue = nullptr;
    ui::Label* brightnessValue = nullptr;
    addSliderRow("水平位置", 0, screenW - 1, settings.spotFixX,
                 " px", &xSlider, &xValue);
    addSliderRow("垂直位置", 0, screenH - 1, settings.spotFixY,
                 " px", &ySlider, &yValue);
    addSliderRow("大小", pollux::kSpotFixMinDiameter, maxDiameter,
                 settings.spotFixDiameter, " px",
                 &diameterSlider, &diameterValue);
    addSliderRow("遮暗程度", 0, 100, 100 - settings.spotFixBrightness, "%",
                 &brightnessSlider, &brightnessValue);

    // No slider starts selected: the first click only selects it (and shows
    // its blue ring) without changing its value.  SpotFixSlider calls
    // SelectSlider() from its HandleEvent in that case.

    // A scaled down white screen with the actual spot drawn at its real
    // position, diameter and opacity.  It is an SVG so Dui can scale it to
    // the preview control without any custom Skia plumbing.
    auto refreshPreview = [preview, xSlider, ySlider, diameterSlider,
                           brightnessSlider, screenW, screenH]() {
        int x = static_cast<int>(xSlider->GetValue() + 0.5);
        int y = static_cast<int>(ySlider->GetValue() + 0.5);
        int diameter = static_cast<int>(diameterSlider->GetValue() + 0.5);
        int darkness = static_cast<int>(brightnessSlider->GetValue() + 0.5);

        const int previewW = 300;
        const int previewH = 200;
        const int cx = x * previewW / screenW;
        const int cy = y * previewH / screenH;
        int radius = diameter * previewW / screenW / 2;
        if (diameter > 0 && radius < 2) {
            radius = 2;
        }
        char opacity[32];
        std::snprintf(opacity, sizeof(opacity), "%.3f",
                      darkness / 100.0);

        std::string svg =
            "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"300\" "
            "height=\"200\" viewBox=\"0 0 300 200\">"
            "<defs><radialGradient id=\"spotGrad\" cx=\"50%\" cy=\"50%\" "
            "r=\"50%\">"
            "<stop offset=\"0\" stop-color=\"#000000\" stop-opacity=\"" +
            std::string(opacity) + "\"/>"
            "<stop offset=\"1\" stop-color=\"#000000\" stop-opacity=\"0\"/>"
            "</radialGradient></defs>"
            "<rect width=\"300\" height=\"200\" fill=\"#FFFFFF\"/>"
            "<rect x=\"0.5\" y=\"0.5\" width=\"299\" height=\"199\" "
            "fill=\"none\" stroke=\"#DADAE0\"/>"
            "<circle cx=\"" + std::to_string(cx) +
            "\" cy=\"" + std::to_string(cy) +
            "\" r=\"" + std::to_string(radius) +
            "\" fill=\"url(#spotGrad)\"/>"
            "<circle cx=\"" + std::to_string(cx) +
            "\" cy=\"" + std::to_string(cy) +
            "\" r=\"" + std::to_string(radius) +
            "\" fill=\"none\" stroke=\"#FF3B30\" stroke-opacity=\"0.28\" "
            "stroke-width=\"1\" stroke-dasharray=\"4 3\"/>"
            "<path d=\"M" + std::to_string(cx) + " " +
            std::to_string(cy - 6) + " V" + std::to_string(cy + 6) +
            " M" + std::to_string(cx - 6) + " " + std::to_string(cy) +
            " H" + std::to_string(cx + 6) +
            "\" stroke=\"#FF3B30\" stroke-opacity=\"0.7\" "
            "stroke-width=\"1\" fill=\"none\"/>"
            "</svg>";
        const std::string path =
            "/tmp/polluxdesk-spotfix-preview-" + std::to_string(x) + "-" +
            std::to_string(y) + "-" + std::to_string(diameter) + "-" +
            std::to_string(darkness) + ".svg";
        pollux::WriteFileAtomic(path, svg);
        preview->SetBkImage(U8String("file='" + path + "'"));
    };

    auto bindSlider = [this, refreshPreview](ui::Slider* slider,
                                             ui::Label* valueLabel,
                                             const char* key,
                                             const char* unit) {
        slider->AttachValueChanged(
            [this, valueLabel, key, unit, refreshPreview](
                const ui::EventArgs& args) {
                int value = static_cast<int>(args.wParam);
                valueLabel->SetText(
                    U8String((std::to_string(value) + unit).c_str()));
                pollux::SaveKey(key, std::to_string(value));
                pollux::NotifyCompositor();
                refreshPreview();
                return true;
            });
    };
    bindSlider(xSlider, xValue, pollux::kKeySpotFixX, " px");
    bindSlider(ySlider, yValue, pollux::kKeySpotFixY, " px");
    bindSlider(diameterSlider, diameterValue,
               pollux::kKeySpotFixDiameter, " px");
    // The stored config keeps a brightness percentage (100 = untouched);
    // the panel presents the more intuitive darkness percentage instead.
    // Sliding right now makes the circle darker, which is what a repair
    // tool for an over-bright pixel should do.
    brightnessSlider->AttachValueChanged(
        [this, brightnessValue, refreshPreview](const ui::EventArgs& args) {
            int darkness = static_cast<int>(args.wParam);
            brightnessValue->SetText(
                U8String((std::to_string(darkness) + "%").c_str()));
            pollux::SaveKey(pollux::kKeySpotFixBrightness,
                            std::to_string(100 - darkness));
            pollux::NotifyCompositor();
            refreshPreview();
            return true;
        });

    // Click the preview to place the centre under the pointer.  The mouse
    // coordinates carried by EventArgs are window-client coordinates, the
    // same space as Control::GetPos().
    preview->AttachButtonDown(
        [preview, xSlider, ySlider, xValue, yValue,
         screenW, screenH, refreshPreview](const ui::EventArgs& args) {
            const ui::UiRect rc = preview->GetPos();
            if (rc.Width() <= 0 || rc.Height() <= 0) {
                return true;
            }
            const int localX = args.ptMouse.x - rc.left;
            const int localY = args.ptMouse.y - rc.top;
            if (localX < 0 || localY < 0 ||
                localX >= rc.Width() || localY >= rc.Height()) {
                return true;
            }
            int x = localX * screenW / rc.Width();
            int y = localY * screenH / rc.Height();
            if (x < 0) x = 0;
            if (y < 0) y = 0;
            if (x >= screenW) x = screenW - 1;
            if (y >= screenH) y = screenH - 1;

            pollux::SaveKey(pollux::kKeySpotFixX, std::to_string(x));
            pollux::SaveKey(pollux::kKeySpotFixY, std::to_string(y));
            pollux::NotifyCompositor();
            xSlider->SetValueNoEvent(x);
            ySlider->SetValueNoEvent(y);
            xValue->SetText(
                U8String((std::to_string(x) + " px").c_str()));
            yValue->SetText(
                U8String((std::to_string(y) + " px").c_str()));
            refreshPreview();
            return true;
        });

    refreshPreview();

    AddNote(panel,
            "用圆形遮罩盖住屏幕上过亮的坏点：遮暗程度 0% 表示不遮挡，"
            "100% 为纯黑。中心最深，向外平滑变淡到透明。数值越大越暗。"
            "先单击滑块选中（出现蓝圈，"
            "此时不改数值），再拖动或用方向键 / + - 键每次加减 1，"
            "也可用旁边的 − / + 按钮；点击左侧预览可设置圆心。"
            "屏幕上的圆形会实时变化。它只改变显示内容，不会修复显示器硬件。");

    AttachBoxOwned(std::move(panelOwner));
}

void SpotFixForm::SelectSlider(ui::Slider* slider)
{
    if (slider == m_pActiveSlider) {
        return;
    }
    if (m_pActiveSlider != nullptr) {
        static_cast<SpotFixSlider*>(m_pActiveSlider)->SetSelected(false);
        m_pActiveSlider->SetAttribute("border_size", "0");
        m_pActiveSlider->SetAttribute("border_round", "2,2");
        m_pActiveSlider->Invalidate();
    }
    m_pActiveSlider = slider;
    if (slider == nullptr) {
        return;
    }
    static_cast<SpotFixSlider*>(slider)->SetSelected(true);
    // A persistent blue outline (not just Dui's dotted focus rectangle) shows
    // which row the arrow/+/- keys will move.
    slider->SetAttribute("border_size", "2");
    slider->SetAttribute("border_round", "12,12");
    slider->SetBorderColor(ui::kControlStateNormal, m_pal.accent);
    slider->SetBorderColor(ui::kControlStateHot, m_pal.accent);
    slider->Invalidate();
}

void SpotFixForm::NudgeActiveSlider(int delta)
{
    if (m_pActiveSlider == nullptr) {
        return;
    }
    int value = static_cast<int>(m_pActiveSlider->GetValue() + 0.5) + delta;
    const int lo = m_pActiveSlider->GetMinValue();
    const int hi = m_pActiveSlider->GetMaxValue();
    if (value < lo) value = lo;
    if (value > hi) value = hi;
    if (value != static_cast<int>(m_pActiveSlider->GetValue() + 0.5)) {
        m_pActiveSlider->SetValue(value);
    }
}

LRESULT SpotFixForm::OnKeyDownMsg(ui::VirtualKeyCode vkCode,
                                   uint32_t modifierKey,
                                   const ui::NativeMsg& nativeMsg,
                                   bool& bHandled)
{
    int delta = 0;
    if (vkCode == ui::kVK_OEM_PLUS || vkCode == ui::kVK_ADD ||
        vkCode == ui::kVK_UP || vkCode == ui::kVK_RIGHT) {
        delta = 1;
    } else if (vkCode == ui::kVK_OEM_MINUS || vkCode == ui::kVK_SUBTRACT ||
               vkCode == ui::kVK_DOWN || vkCode == ui::kVK_LEFT) {
        delta = -1;
    }
    if (delta != 0 && m_pActiveSlider != nullptr) {
        NudgeActiveSlider(delta);
        bHandled = true;
        return 0;
    }
    return BaseClass::OnKeyDownMsg(vkCode, modifierKey, nativeMsg, bHandled);
}
