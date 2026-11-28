#ifndef EXAMPLES_POLLUXDESK_SETTINGS_FORM_H_
#define EXAMPLES_POLLUXDESK_SETTINGS_FORM_H_

#include "dui/dui.h"

#include "PolluxI18n.h"
#include "PolluxIme.h"
#include "PolluxPower.h"
#include "PolluxSettings.h"

#include <ctime>
#include <string>
#include <vector>

/** PolluxOS System Settings.
 *
 *  A macOS System Settings-shaped window: a grouped sidebar on the left and a
 *  content panel of rounded cards on the right.  Everything the app changes is
 *  written to $HOME/.config/polluxdesk/settings.conf, which the shell and the
 *  compositor already poll, so there is no apply button and no private
 *  protocol -- a choice is live within a second.
 *
 *  Language is the exception that needs the app to redraw itself: the strings
 *  are baked into the controls when they are created, so a language change
 *  rebuilds the tree from the notification timer rather than from the click
 *  handler (deleting the button that is handling its own click would be a
 *  use-after-free).
 */
class SettingsForm : public ui::WindowImplBase
{
    typedef ui::WindowImplBase BaseClass;
public:
    explicit SettingsForm(const std::string& startSection = std::string());
    virtual ~SettingsForm() override;
    U8String GetSkinFolder() override;
    U8String GetSkinFile() override;
    void GetCreateWindowAttributes(ui::WindowCreateAttributes& attrs) override;
    void OnInitWindow() override;

private:
    // Sidebar order. The numbers are what argv[1] and ShowSection() use.
    enum Section {
        kAppearance = 0,
        kWallpaper,
        kNetwork,
        kWifi,
        kLanguage,
        kKeyboard,
        kDateTime,
        kBattery,
        kAbout,
        kSectionCount
    };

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

    void BuildUi();
    void ShowSection(int index);
    void RebuildUi();
    void ScheduleRebuild();
    void RefreshSidebar();
    void BuildPalette();

    // Small builders shared by every panel, so the cards line up without each
    // panel repeating twelve attributes per control.
    ui::Button* MakeSidebarItem(const char* label, int section);
    ui::Label*  AddTitle(ui::VBox* panel, const char* text);
    ui::VBox*   AddCard(ui::VBox* panel);
    ui::HBox*   AddRow(ui::VBox* card, const char* label,
                       const char* detail = nullptr, int height = 46);
    void        AddDivider(ui::VBox* card);
    ui::Label*  AddNote(ui::VBox* panel, const char* text);
    ui::Button* MakeChip(const char* text, bool selected, int width = 0);
    ui::Button* MakeAction(const char* text, bool primary = false);
    ui::Button* MakeSwatch(const char* color, bool selected);
    ui::Label*  MakeLabel(const char* text, const char* font, const char* color);

    void BuildAppearancePanel(ui::VBox* panel);
    void BuildWallpaperPanel(ui::VBox* panel);
    void BuildNetworkPanel(ui::VBox* panel);
    void BuildWifiPanel(ui::VBox* panel);
    void BuildLanguagePanel(ui::VBox* panel);
    void BuildKeyboardPanel(ui::VBox* panel);
    void BuildDateTimePanel(ui::VBox* panel);
    void BuildBatteryPanel(ui::VBox* panel);
    void BuildAboutPanel(ui::VBox* panel);

    // Power section ---------------------------------------------------------
    void AddPowerChoice(ui::VBox* card, const char* label, const char* key,
                        int current, const int* values,
                        const char* const* names, int count);
    void AddPowerActionChoice(ui::VBox* card, const char* label,
                              const std::string& current,
                              const char* const* values,
                              const char* const* names, int count);
    void StartPowerTimer();
    void StopPowerTimer();
    void RefreshBatteryStatus();
    void SetPowerStatus(const U8String& text, bool error);

    void SetAppearance(const char* value);
    void SetAccent(const char* value);
    void SetDockSize(int px);
    void SetDockPosition(const char* value);
    void ApplyWallpaper(const char* name);
    void ApplyResolution(const char* value);
    void NotifyCompositor();

    // Language preference list.
    void SetPreferredLanguage(const std::string& code);
    void AddLanguage(const std::string& code);
    void RemoveLanguage(const std::string& code);
    void MoveLanguage(const std::string& code, int delta);
    void SetInputSource(const char* code);
    void RefreshKeyboardStatus();

    // Date & time section ---------------------------------------------------
    void UpdateDateTimeClock();
    bool ApplyTimeInput(bool announce);
    void SyncTimeInput();
    void SetEditNow(const char* statusKey);
    void RefreshTimeEditor();
    void UpdateCalendarGrid();
    void SelectCalendarDay(int slot);
    void StepCalendarMonth(int delta);
    void JumpCalendarToToday();
    void SelectTimezone(const std::string& zone);
    void ApplySystemTime();
    void SyncNetworkTime();
    bool StartTimedRequest(const char* op, const std::string& arg, int kind);
    void PollTimedRequest();
    void SetTimeStatus(const U8String& text, bool error);
    void StopDateTimeTimer();

    ui::VBox*  m_pSidebar = nullptr;    // sidebar, kept for hit test only
    ui::VBox*  m_pPanel = nullptr;      // section content
    ui::VBox*  m_pContent = nullptr;    // right-hand column
    ui::Label* m_pStatus = nullptr;     // per-panel status line
    ui::Button* m_sidebarButtons[kSectionCount] = {};

    Palette     m_pal;
    int         m_currentSection = kAppearance;
    std::string m_startSection;
    size_t      m_rebuildTimerId = 0;
    bool        m_showLanguagePicker = false;

    // Keyboard section.
    pollux::ImeRichEdit* m_pImeTest = nullptr;
    ui::Label*    m_pImeStatus = nullptr;

    // Date & time section.  m_editEpoch is the value the panel will write;
    // the calendar edits its date half and the RichEdit its time half.
    time_t     m_editEpoch = 0;
    bool       m_editDirty = false;
    int        m_calYear = 0;       // month the grid shows, not the selection
    int        m_calMonth = 0;
    std::string m_zone;
    size_t     m_timeTimerId = 0;

    ui::Label* m_pEditTime = nullptr;
    ui::Label* m_pEditDate = nullptr;
    ui::Label* m_pNowLine = nullptr;
    ui::Label* m_pCalendarMonth = nullptr;
    ui::Label* m_pZoneLine = nullptr;
    ui::Label* m_pTimeStatus = nullptr;
    ui::RichEdit* m_pTimeInput = nullptr;
    ui::Button* m_calendarDays[42] = {};
    ui::Button* m_pZoneButtons[pollux::kTimezoneCount] = {};

    std::string m_pendingToken;
    int         m_pendingKind = 0;
    unsigned long long m_pendingDeadlineMs = 0;

    // Battery section.  The health report is read once when the panel opens
    // (acpiconf is not cheap); the dynamic labels are refreshed by the power
    // timer while the section stays visible.
    size_t     m_powerTimerId = 0;
    pollux::BatteryHealth m_batteryHealth;
    ui::Label* m_pBatteryPercent = nullptr;
    ui::Label* m_pBatteryState = nullptr;
    ui::Label* m_pBatteryRemaining = nullptr;
    ui::Label* m_pBatteryHealthLine = nullptr;
    ui::Label* m_pBatteryCapacityLine = nullptr;
    ui::Label* m_pPowerService = nullptr;
    ui::Label* m_pPowerStatus = nullptr;
};

#endif // EXAMPLES_POLLUXDESK_SETTINGS_FORM_H_
