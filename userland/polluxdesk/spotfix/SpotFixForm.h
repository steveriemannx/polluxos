#ifndef POLLUXDESK_SPOTFIX_FORM_H_
#define POLLUXDESK_SPOTFIX_FORM_H_

#include "dui/dui.h"

#include <memory>
#include <string>

/** Standalone screen spot-fix panel.
 *
 *  The Settings app is deliberately not involved: this little window owns
 *  the circular dimming controls and the compositor draws the mask itself.
 *  Opening the app immediately enables the mask; the bright spot parameters
 *  are still shared through settings.conf so the compositor can draw it
 *  without a private protocol.
 */
class SpotFixForm : public ui::WindowImplBase
{
    typedef ui::WindowImplBase BaseClass;
public:
    SpotFixForm();
    virtual ~SpotFixForm() override;

    U8String GetSkinFolder() override;
    U8String GetSkinFile() override;
    void GetCreateWindowAttributes(ui::WindowCreateAttributes& attrs) override;
    void OnInitWindow() override;
    LRESULT OnKeyDownMsg(ui::VirtualKeyCode vkCode, uint32_t modifierKey,
                         const ui::NativeMsg& nativeMsg,
                         bool& bHandled) override;

private:
    struct Palette {
        std::string windowBg;
        std::string sidebarBg;
        std::string cardBg;
        std::string cardBorder;
        std::string text;
        std::string hint;
        std::string accent;
        std::string accentSoft;
        std::string selection;
        std::string fieldBg;
        std::string danger;
    };

    void BuildPalette();
    void BuildUi();
    std::unique_ptr<ui::Label> MakeLabel(const char* text, const char* font,
                         const char* color);
    ui::Label* AddTitle(ui::VBox* panel, const char* text);
    ui::VBox* AddCard(ui::VBox* panel);
    void AddDivider(ui::VBox* card);
    ui::Label* AddNote(ui::VBox* panel, const char* text);
    std::unique_ptr<ui::Button> MakeAction(const char* text, bool primary = false);
    void NudgeActiveSlider(int delta);
    void SelectSlider(ui::Slider* slider);

    Palette m_pal;
    ui::Slider* m_pActiveSlider = nullptr;
};

#endif // POLLUXDESK_SPOTFIX_FORM_H_
