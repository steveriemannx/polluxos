#include "DocsForm.h"

#include "Markdown.h"

#include <memory>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace {

const std::string kTransparent = "#00000000";

const int kSidebarWidth = 250;
const int kHeaderHeight = 54;

std::string WithAlpha(const std::string& colour, const char* alpha)
{
    if (colour.size() != 9 || colour[0] != '#') {
        return colour;
    }
    return "#" + std::string(alpha) + colour.substr(3);
}

std::string ShellQuote(const std::string& arg)
{
    std::string quoted = "'";
    for (char c : arg) {
        if (c == '\'') {
            quoted += "'\\''";
        } else {
            quoted += c;
        }
    }
    quoted += "'";
    return quoted;
}

std::string Num(int value)
{
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%d", value);
    return buffer;
}

/** Code has to survive the XML parser as well as the Markdown reader: every
 *  line is escaped and the breaks become explicit <br/> tags. */
std::string CodeMarkup(const std::string& text)
{
    std::string escaped = docs::EscapeXml(text);
    std::string out;
    out.reserve(escaped.size() + 16);
    for (char c : escaped) {
        if (c == '\n') {
            out += "<br/>";
        } else {
            out += c;
        }
    }
    return out;
}

}  // namespace

// ---------------------------------------------------------------------------
// Window
// ---------------------------------------------------------------------------
DocsForm::DocsForm() = default;

DocsForm::~DocsForm()
{
    if (m_timerId > 0) {
        ui::GlobalManager::Instance().Timer().RemoveTimer(m_timerId);
        m_timerId = 0;
    }
}

U8String DocsForm::GetSkinFolder()
{
    return "";
}

U8String DocsForm::GetSkinFile()
{
    // Pure code mode: no layout XML is loaded.
    return "";
}

void DocsForm::GetCreateWindowAttributes(ui::WindowCreateAttributes& attrs)
{
    attrs.m_bInitSizeDefined = true;
    attrs.m_szInitSize.cx = 1120;
    attrs.m_szInitSize.cy = 620;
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

void DocsForm::OnInitWindow()
{
    SetShadowAttached(false);

    m_settings = pollux::Load();
    m_settingsMtime = pollux::MtimeNs(pollux::ConfigPath());
    ApplyAppearance();

    m_catalog = docs::Catalog();

    // Open the document the caller asked for, or the README that the Help menu
    // used to dump into a terminal, or whatever the catalog leads with.
    std::string start = m_startDocument;
    if (!start.empty() && start[0] != '/' && access(start.c_str(), R_OK) != 0) {
        start = docs::Root() + "/" + start;
    }
    if (start.empty()) {
        for (const docs::DocEntry& entry : m_catalog) {
            if (entry.path.size() >= 9 &&
                entry.path.compare(entry.path.size() - 9, 9, "README.md") == 0) {
                start = entry.path;
                break;
            }
        }
    }
    if (start.empty() && !m_catalog.empty()) {
        start = m_catalog.front().path;
    }

    BuildUi();
    BaseClass::OnInitWindow();

    m_docPath = start;
    m_historyIndex = -1;
    if (!start.empty()) {
        m_history.push_back(start);
        m_historyIndex = 0;
    }
    RenderSidebar();
    RenderDocument();
    UpdateChrome();

    constexpr int32_t kRepeatForSession = 0x7FFFFFFF;
    m_timerId = ui::GlobalManager::Instance().Timer().AddTimer(
        GetWeakFlag(), [this]() { RebuildUi(); }, 1000, kRepeatForSession);
}

// ---------------------------------------------------------------------------
// Appearance
// ---------------------------------------------------------------------------
void DocsForm::ApplyAppearance()
{
    const bool dark = pollux::IsDark(m_settings);
    m_pal.accent = U8String(pollux::AccentHex(m_settings));
    m_pal.selection = WithAlpha(m_pal.accent, "33");

    if (dark) {
        m_pal.windowBg    = "#FF1C1C1E";
        m_pal.sidebarBg   = "#FF232325";
        m_pal.headerBg    = "#FF1C1C1E";
        m_pal.hairline    = "#26FFFFFF";
        m_pal.textStrong  = "#FFF5F5F7";
        m_pal.textBody    = "#FFD8D8DC";
        m_pal.textHint    = "#FF98989D";
        m_pal.cardBg      = "#FF242426";
        m_pal.cardBorder  = "#26FFFFFF";
        m_pal.codeBg      = "#FF2C2C2E";
        m_pal.codeBorder  = "#26FFFFFF";
        m_pal.codeText    = "#FFE5B27A";
        m_pal.quoteBar    = "#FF5A5A60";
        m_pal.link        = "#FF6FB3FF";
        m_pal.linkHover   = "#FF9CCBFF";
    } else {
        m_pal.windowBg    = "#FFFFFFFF";
        m_pal.sidebarBg   = "#FFF5F5F7";
        m_pal.headerBg    = "#FFFFFFFF";
        m_pal.hairline    = "#22000000";
        m_pal.textStrong  = "#FF1D1D1F";
        m_pal.textBody    = "#FF3A3A3C";
        m_pal.textHint    = "#FF8E8E93";
        m_pal.cardBg      = "#FFFAFAFC";
        m_pal.cardBorder  = "#18000000";
        m_pal.codeBg      = "#FFF3F3F6";
        m_pal.codeBorder  = "#14000000";
        m_pal.codeText    = "#FF9A4B00";
        m_pal.quoteBar    = "#FFC7C7CC";
        m_pal.link        = "#FF0A66C2";
        m_pal.linkHover   = "#FF08498C";
    }
}

// ---------------------------------------------------------------------------
// Chrome
// ---------------------------------------------------------------------------
void DocsForm::BuildUi()
{
    m_pSidebarScroll = nullptr;
    m_pDocScroll = nullptr;
    m_pDocBox = nullptr;
    m_pTitle = nullptr;
    m_pPath = nullptr;
    m_pBack = nullptr;
    m_pForward = nullptr;

    auto pRootOwner = std::make_unique<ui::VBox>(this);
    ui::VBox* pRoot = pRootOwner.get();
    pRoot->SetBkColor(m_pal.windowBg);
    pRoot->SetBorderColor(kTransparent);
    pRoot->SetAttribute("border_size", "0");
    pRoot->SetAttribute("padding", "0,0,0,0");

    BuildHeader(pRoot);

    auto pHairlineOwner = std::make_unique<ui::Control>(this);
    ui::Control* pHairline = pHairlineOwner.get();
    pHairline->SetAttribute("width", "stretch");
    pHairline->SetAttribute("height", "1");
    pHairline->SetBkColor(m_pal.hairline);
    pHairline->SetMouseEnabled(false);
    pRoot->AddOwnedItem(std::move(pHairlineOwner));

    BuildBody(pRoot);

    AttachBoxOwned(std::move(pRootOwner));

    for (ui::VScrollBox* box : { m_pSidebarScroll, m_pDocScroll }) {
        if (box != nullptr) {
            PrepareScrollBox(box);
        }
    }
}

void DocsForm::BuildHeader(ui::VBox* pRoot)
{
    auto pHeaderOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* pHeader = pHeaderOwner.get();
    pHeader->SetAttribute("width", "stretch");
    pHeader->SetAttribute("height", Num(kHeaderHeight));
    // 13 px above and below the 28 px controls centres them in the 54 px bar:
    // the HBox lays children out from the top, and child_valign is not honoured
    // by the default horizontal layout.
    pHeader->SetAttribute("padding", "12,13,12,13");
    pHeader->SetAttribute("child_valign", "center");
    pHeader->SetBkColor(m_pal.headerBg);

    auto makeNav = [this, pHeader](const char* text) {
        auto buttonOwner = std::make_unique<ui::Button>(this);
        ui::Button* button = buttonOwner.get();
        button->SetText(U8String(text));
        button->SetAttribute("font", "system_12");
        button->SetAttribute("width", "56");
        button->SetAttribute("height", "28");
        button->SetAttribute("margin", "0,0,6,0");
        button->SetAttribute("text_align", "hcenter,vcenter");
        button->SetAttribute("cursor_type", "hand");
        SetAllStateColors(button, m_pal.selection);
        button->SetStateTextColor(ui::kControlStateNormal, m_pal.textBody);
        button->SetStateTextColor(ui::kControlStateHot, m_pal.textBody);
        button->SetStateTextColor(ui::kControlStatePushed, m_pal.textStrong);
        button->SetStateTextColor(ui::kControlStateDisabled, m_pal.textHint);
        SetRadius(button, 7, true);
        pHeader->AddOwnedItem(std::move(buttonOwner));
        return button;
    };

    // History navigation.  SetEnable() greys them out at the ends of it.
    m_pBack = makeNav("返回");
    m_pBack->AttachClick([this](const ui::EventArgs&) {
        if (m_historyIndex > 0) {
            --m_historyIndex;
            PostNavigate(m_history[static_cast<size_t>(m_historyIndex)], false);
        }
        return true;
    });

    m_pForward = makeNav("前进");
    m_pForward->AttachClick([this](const ui::EventArgs&) {
        if (m_historyIndex + 1 < static_cast<int>(m_history.size())) {
            ++m_historyIndex;
            PostNavigate(m_history[static_cast<size_t>(m_historyIndex)], false);
        }
        return true;
    });

    m_pTitle = AddLabel(pHeader, "", "system_bold_16", m_pal.textStrong,
                        "auto", "stretch", "14,0,0,0");

    auto pSpacerOwner = std::make_unique<ui::Control>(this);
    ui::Control* pSpacer = pSpacerOwner.get();
    pSpacer->SetAttribute("width", "stretch");
    pSpacer->SetMouseEnabled(false);
    pHeader->AddOwnedItem(std::move(pSpacerOwner));

    m_pPath = AddLabel(pHeader, "", "system_12", m_pal.textHint,
                       "auto", "stretch", "0,0,0,0");
    m_pPath->SetAttribute("text_align", "right,vcenter");
    m_pPath->SetAttribute("valign", "center");

    pRoot->AddOwnedItem(std::move(pHeaderOwner));
}

void DocsForm::BuildBody(ui::VBox* pRoot)
{
    auto pBodyOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* pBody = pBodyOwner.get();
    pBody->SetAttribute("width", "stretch");
    pBody->SetAttribute("height", "stretch");

    BuildSidebar(pBody);

    auto pHairlineOwner = std::make_unique<ui::Control>(this);
    ui::Control* pHairline = pHairlineOwner.get();
    pHairline->SetAttribute("width", "1");
    pHairline->SetAttribute("height", "stretch");
    pHairline->SetBkColor(m_pal.hairline);
    pHairline->SetMouseEnabled(false);
    pBody->AddOwnedItem(std::move(pHairlineOwner));

    BuildContent(pBody);
    pRoot->AddOwnedItem(std::move(pBodyOwner));
}

void DocsForm::BuildSidebar(ui::HBox* pParent)
{
    auto pSidebarOwner = std::make_unique<ui::VBox>(this);
    ui::VBox* pSidebar = pSidebarOwner.get();
    pSidebar->SetAttribute("width", Num(kSidebarWidth));
    pSidebar->SetAttribute("height", "stretch");
    pSidebar->SetAttribute("padding", "10,8,10,8");
    pSidebar->SetBkColor(m_pal.sidebarBg);

    auto m_pSidebarScrollOwner = std::make_unique<ui::VScrollBox>(this);
    m_pSidebarScroll = m_pSidebarScrollOwner.get();
    m_pSidebarScroll->SetAttribute("width", "stretch");
    m_pSidebarScroll->SetAttribute("height", "stretch");
    pSidebar->AddOwnedItem(std::move(m_pSidebarScrollOwner));

    pParent->AddOwnedItem(std::move(pSidebarOwner));
}

void DocsForm::BuildContent(ui::HBox* pParent)
{
    auto pContentOwner = std::make_unique<ui::VBox>(this);
    ui::VBox* pContent = pContentOwner.get();
    pContent->SetAttribute("width", "stretch");
    pContent->SetAttribute("height", "stretch");
    pContent->SetAttribute("padding", "0,0,0,0");
    pContent->SetBkColor(m_pal.windowBg);

    auto pPageOwner = std::make_unique<ui::VBox>(this);
    ui::VBox* pPage = pPageOwner.get();
    pPage->SetAttribute("width", "stretch");
    pPage->SetAttribute("height", "stretch");
    pPage->SetAttribute("padding", "26,20,26,20");

    auto m_pDocScrollOwner = std::make_unique<ui::VScrollBox>(this);
    m_pDocScroll = m_pDocScrollOwner.get();
    m_pDocScroll->SetAttribute("width", "stretch");
    m_pDocScroll->SetAttribute("height", "stretch");
    auto m_pDocBoxOwner = std::make_unique<ui::VBox>(this);
    m_pDocBox = m_pDocBoxOwner.get();
    m_pDocBox->SetAttribute("width", "stretch");
    m_pDocBox->SetAttribute("height", "auto");
    m_pDocScroll->AddOwnedItem(std::move(m_pDocBoxOwner));

    pPage->AddOwnedItem(std::move(m_pDocScrollOwner));
    pContent->AddOwnedItem(std::move(pPageOwner));
    pParent->AddOwnedItem(std::move(pContentOwner));
}

void DocsForm::RebuildUi()
{
    const unsigned long long mtime = pollux::MtimeNs(pollux::ConfigPath());
    if (mtime == m_settingsMtime) {
        return;
    }
    m_settingsMtime = mtime;
    m_settings = pollux::Load();
    ApplyAppearance();

    // Between ticks, never inside an event handler: AttachBoxOwned deletes the
    // previous control tree synchronously.
    BuildUi();
    RenderSidebar();
    RenderDocument();
    UpdateChrome();
    if (m_pDocScroll != nullptr) {
        m_pDocScroll->SetScrollPosY(0);
    }
}

// ---------------------------------------------------------------------------
// Sidebar and page
// ---------------------------------------------------------------------------
void DocsForm::RenderSidebar()
{
    if (m_pSidebarScroll == nullptr) {
        return;
    }
    m_pSidebarScroll->RemoveAllItems();

    std::string section;
    for (const docs::DocEntry& entry : m_catalog) {
        if (entry.section != section) {
            section = entry.section;
            AddLabel(m_pSidebarScroll, section, "system_12", m_pal.textHint,
                     "stretch", "26", "10,8,0,2");
        }
        ui::ButtonHBox* pRow = AddDocRow(m_pSidebarScroll, entry.title,
                                         entry.path, entry.path == m_docPath);
        const std::string path = entry.path;
        pRow->AttachClick([this, path](const ui::EventArgs&) {
            PostNavigate(path, true);
            return true;
        });
    }
    SyncScrollRange(m_pSidebarScroll);
}

void DocsForm::RenderDocument()
{
    if (m_pDocBox == nullptr) {
        return;
    }
    m_pDocBox->RemoveAllItems();

    std::string text;
    std::string error;
    if (m_docPath.empty() || !docs::ReadFile(m_docPath, text, error)) {
        RenderMessage(error.empty() ? "没有可显示的文档。" : error);
        SyncScrollRange(m_pDocScroll);
        return;
    }

    const std::vector<docs::Block> blocks = docs::ParseMarkdown(text);
    bool first = true;
    for (const docs::Block& block : blocks) {
        switch (block.kind) {
        case docs::BlockKind::Spacer:
            break;
        case docs::BlockKind::Heading:
            RenderHeading(m_pDocBox, block, first);
            first = false;
            break;
        case docs::BlockKind::Paragraph:
            RenderParagraph(m_pDocBox, block.text);
            first = false;
            break;
        case docs::BlockKind::Bullets:
            RenderBullets(m_pDocBox, block.items);
            first = false;
            break;
        case docs::BlockKind::Code:
            RenderCode(m_pDocBox, block.text);
            first = false;
            break;
        case docs::BlockKind::Quote:
            RenderQuote(m_pDocBox, block.text);
            first = false;
            break;
        case docs::BlockKind::Rule:
            RenderRule(m_pDocBox);
            break;
        case docs::BlockKind::Table:
            RenderTable(m_pDocBox, block.rows);
            first = false;
            break;
        }
    }
    SyncScrollRange(m_pDocScroll);
}

void DocsForm::RenderHeading(ui::VBox* pParent, const docs::Block& block, bool first)
{
    const char* font = "system_bold_14";
    switch (block.level) {
    case 1:  font = "system_bold_22"; break;
    case 2:  font = "system_bold_18"; break;
    case 3:  font = "system_bold_16"; break;
    default: font = "system_bold_14"; break;
    }
    const std::string margin = first ? "0,0,0,10" : "0,14,0,10";
    AddLabel(pParent, block.text, font, m_pal.textStrong,
             "stretch", "auto", margin);
}

void DocsForm::RenderParagraph(ui::VBox* pParent, const std::string& text)
{
    const std::string markup = docs::InlineMarkup(text, m_pal.link, m_pal.codeText);
    AddRichText(pParent, markup, "system_14", m_pal.textBody, "0,0,0,12");
}

void DocsForm::RenderBullets(ui::VBox* pParent, const std::vector<std::string>& items)
{
    for (const std::string& item : items) {
        auto pRowOwner = std::make_unique<ui::HBox>(this);
        ui::HBox* pRow = pRowOwner.get();
        pRow->SetAttribute("width", "stretch");
        pRow->SetAttribute("height", "auto");
        pRow->SetAttribute("margin", "0,0,0,5");
        pRow->SetAttribute("child_valign", "top");

        ui::Label* pDot = AddLabel(pRow, "•", "system_14", m_pal.accent,
                                   "16", "auto", "0,0,0,0");
        pDot->SetAttribute("text_align", "left,top");

        AddRichText(pRow, docs::InlineMarkup(item, m_pal.link, m_pal.codeText),
                    "system_14", m_pal.textBody, "0,0,0,0");
        pParent->AddOwnedItem(std::move(pRowOwner));
    }
    // The last bullet already carries the row margin; the list as a whole needs
    // a little air before whatever follows it.
    auto pGapOwner = std::make_unique<ui::Control>(this);
    ui::Control* pGap = pGapOwner.get();
    pGap->SetAttribute("width", "stretch");
    pGap->SetAttribute("height", "7");
    pGap->SetMouseEnabled(false);
    pParent->AddOwnedItem(std::move(pGapOwner));
}

void DocsForm::RenderCode(ui::VBox* pParent, const std::string& text)
{
    auto pPanelOwner = std::make_unique<ui::VBox>(this);
    ui::VBox* pPanel = pPanelOwner.get();
    pPanel->SetAttribute("width", "stretch");
    pPanel->SetAttribute("height", "auto");
    pPanel->SetAttribute("margin", "0,0,0,14");
    pPanel->SetAttribute("padding", "12,10,12,10");
    pPanel->SetBkColor(m_pal.codeBg);
    pPanel->SetBorderColor(m_pal.codeBorder);
    pPanel->SetAttribute("border_size", "1");
    SetRadius(pPanel, 8, false);

    AddRichText(pPanel, CodeMarkup(text), "system_12", m_pal.codeText, "0,0,0,0");
    pParent->AddOwnedItem(std::move(pPanelOwner));
}

void DocsForm::RenderQuote(ui::VBox* pParent, const std::string& text)
{
    auto pPanelOwner = std::make_unique<ui::VBox>(this);
    ui::VBox* pPanel = pPanelOwner.get();
    pPanel->SetAttribute("width", "stretch");
    pPanel->SetAttribute("height", "auto");
    pPanel->SetAttribute("margin", "0,0,0,14");
    pPanel->SetAttribute("padding", "12,10,12,10");
    pPanel->SetBkColor(m_pal.cardBg);
    pPanel->SetBorderColor(m_pal.cardBorder);
    pPanel->SetAttribute("border_size", "1");
    SetRadius(pPanel, 8, false);

    AddRichText(pPanel, docs::InlineMarkup(text, m_pal.link, m_pal.codeText),
                "system_italic_14", m_pal.textHint, "0,0,0,0");
    pParent->AddOwnedItem(std::move(pPanelOwner));
}

void DocsForm::RenderRule(ui::VBox* pParent)
{
    auto pRuleOwner = std::make_unique<ui::Control>(this);
    ui::Control* pRule = pRuleOwner.get();
    pRule->SetAttribute("width", "stretch");
    pRule->SetAttribute("height", "1");
    pRule->SetAttribute("margin", "0,4,0,16");
    pRule->SetBkColor(m_pal.hairline);
    pRule->SetMouseEnabled(false);
    pParent->AddOwnedItem(std::move(pRuleOwner));
}

void DocsForm::RenderTable(ui::VBox* pParent,
                           const std::vector<std::vector<std::string>>& rows)
{
    if (rows.empty()) {
        return;
    }

    size_t columns = 0;
    for (const std::vector<std::string>& row : rows) {
        columns = std::max(columns, row.size());
    }
    if (columns == 0) {
        return;
    }

    auto pTableOwner = std::make_unique<ui::VBox>(this);
    ui::VBox* pTable = pTableOwner.get();
    pTable->SetAttribute("width", "stretch");
    pTable->SetAttribute("height", "auto");
    pTable->SetAttribute("margin", "0,0,0,16");
    pTable->SetAttribute("padding", "0,0,0,0");
    pTable->SetBkColor(m_pal.cardBg);
    pTable->SetBorderColor(m_pal.cardBorder);
    pTable->SetAttribute("border_size", "1");
    SetRadius(pTable, 8, false);

    for (size_t r = 0; r < rows.size(); ++r) {
        if (r != 0) {
            auto pLineOwner = std::make_unique<ui::Control>(this);
            ui::Control* pLine = pLineOwner.get();
            pLine->SetAttribute("width", "stretch");
            pLine->SetAttribute("height", "1");
            pLine->SetBkColor(m_pal.hairline);
            pLine->SetMouseEnabled(false);
            pTable->AddOwnedItem(std::move(pLineOwner));
        }

        auto pRowOwner = std::make_unique<ui::HBox>(this);
        ui::HBox* pRow = pRowOwner.get();
        pRow->SetAttribute("width", "stretch");
        pRow->SetAttribute("height", "auto");
        pRow->SetAttribute("padding", "12,8,12,8");
        pRow->SetAttribute("child_valign", "top");

        for (size_t c = 0; c < columns; ++c) {
            const std::string cell = c < rows[r].size() ? rows[r][c] : std::string();
            const std::string margin = (c + 1 < columns) ? "0,0,12,0" : "0,0,0,0";
            if (r == 0) {
                AddRichText(pRow, "<b>" + docs::InlineMarkup(cell, m_pal.link,
                                                             m_pal.codeText) + "</b>",
                            "system_bold_12", m_pal.textStrong, margin);
            } else {
                AddRichText(pRow, docs::InlineMarkup(cell, m_pal.link, m_pal.codeText),
                            "system_12", m_pal.textBody, margin);
            }
        }
        pTable->AddOwnedItem(std::move(pRowOwner));
    }
    pParent->AddOwnedItem(std::move(pTableOwner));
}

void DocsForm::RenderMessage(const std::string& text)
{
    auto pLineOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* pLine = pLineOwner.get();
    pLine->SetAttribute("width", "stretch");
    pLine->SetAttribute("height", "60");
    pLine->SetAttribute("padding", "4,0,4,0");
    AddLabel(pLine, text, "system_14", m_pal.textHint, "stretch", "stretch", "");
    m_pDocBox->AddOwnedItem(std::move(pLineOwner));
}

// ---------------------------------------------------------------------------
// Controls
// ---------------------------------------------------------------------------
ui::Label* DocsForm::AddLabel(ui::Box* parent, const std::string& text,
                              const std::string& font, const std::string& colour,
                              const std::string& width, const std::string& height,
                              const std::string& margin)
{
    auto labelOwner = std::make_unique<ui::Label>(this);
    ui::Label* label = labelOwner.get();
    label->SetText(U8String(text));
    label->SetAttribute("font", font);
    label->SetStateTextColor(ui::kControlStateNormal, colour);
    label->SetStateTextColor(ui::kControlStateDisabled, colour);
    label->SetAttribute("text_align", "left,vcenter");
    label->SetMouseEnabled(false);
    // Sizes have to be in place before AddOwnedItem(): dui arranges a box when a
    // child is added, and setting them afterwards does not run that again.
    if (!width.empty()) {
        label->SetAttribute("width", width);
    }
    if (!height.empty()) {
        label->SetAttribute("height", height);
    }
    if (!margin.empty()) {
        label->SetAttribute("margin", margin);
    }
    parent->AddOwnedItem(std::move(labelOwner));
    return label;
}

ui::RichText* DocsForm::AddRichText(ui::Box* parent, const std::string& markup,
                                    const std::string& font, const std::string& colour,
                                    const std::string& margin)
{
    auto pTextOwner = std::make_unique<ui::RichText>(this);
    ui::RichText* pText = pTextOwner.get();
    pText->SetAttribute("width", "stretch");
    pText->SetAttribute("height", "auto");
    pText->SetAttribute("word_wrap", "true");
    if (!margin.empty()) {
        pText->SetAttribute("margin", margin);
    }
    pText->SetFontId(font);
    pText->SetTextColor(colour);
    // RichText draws a link in the body colour unless it is told which colour
    // a link has; a browser where links read as plain text is a dead end.
    pText->SetAttribute("default_link_font_color", m_pal.link);
    pText->SetAttribute("hover_link_font_color", m_pal.linkHover);
    pText->SetAttribute("mouse_down_link_font_color", m_pal.linkHover);
    pText->SetAttribute("link_font_underline", "true");
    pText->SetTextPadding(ui::UiPadding(0, 0, 0, 0), false);
    pText->SetText(U8String(markup));
    pText->AttachLinkClick([this](const ui::EventArgs& args) {
        // RichText hands the URL over as a plain C string in wParam.
        const char* url = reinterpret_cast<const char*>(args.wParam);
        if (url != nullptr && url[0] != '\0') {
            OpenLink(url);
        }
        return true;
    });
    parent->AddOwnedItem(std::move(pTextOwner));
    return pText;
}

ui::ButtonHBox* DocsForm::AddDocRow(ui::Box* parent, const std::string& title,
                                    const std::string& path, bool selected)
{
    auto pRowOwner = std::make_unique<ui::ButtonHBox>(this);
    ui::ButtonHBox* pRow = pRowOwner.get();
    pRow->SetAttribute("width", "stretch");
    pRow->SetAttribute("height", "32");
    pRow->SetAttribute("margin", "0,1,0,1");
    pRow->SetAttribute("padding", "10,0,8,0");
    pRow->SetAttribute("cursor_type", "hand");
    SetAllStateColors(pRow, selected ? m_pal.selection : kTransparent);
    SetRadius(pRow, 7, true);
    pRow->SetToolTipText(docs::DisplayPath(path).c_str());

    AddLabel(pRow, title, "system_14",
             selected ? m_pal.textStrong : m_pal.textBody,
             "stretch", "stretch", "");
    parent->AddOwnedItem(std::move(pRowOwner));
    return pRow;
}

void DocsForm::SetRadius(ui::Control* control, int radius, bool interactive)
{
    const ui::UiSize size(radius, radius);
    control->SetStateColorRound(ui::kControlStateNormal, size, false);
    if (interactive) {
        control->SetStateColorRound(ui::kControlStateHot, size, false);
        control->SetStateColorRound(ui::kControlStatePushed, size, false);
        control->SetStateColorRound(ui::kControlStateDisabled, size, false);
    }
    control->SetAttribute("border_round",
                          ui::StringUtil::Printf("%d,%d", radius, radius));
}

void DocsForm::SetAllStateColors(ui::Control* control, const std::string& colour)
{
    control->SetStateColor(ui::kControlStateNormal, colour);
    control->SetStateColor(ui::kControlStateHot, colour);
    control->SetStateColor(ui::kControlStatePushed, colour);
    control->SetStateColor(ui::kControlStateDisabled, colour);
}

void DocsForm::PrepareScrollBox(ui::VScrollBox* box)
{
    if (box == nullptr) {
        return;
    }
    box->EnableScrollBar(true, false);
    box->SetVerScrollUnitPixels(48, true);
    box->SetBkColor(kTransparent);
    box->SetBorderColor(kTransparent);
    ui::ScrollBar* bar = box->GetVScrollBar();
    if (bar != nullptr) {
        bar->SetClass("vscrollbar");
        bar->SetAutoHideScroll(false);
    }
}

void DocsForm::SyncScrollRange(ui::VScrollBox* box)
{
    if (box == nullptr) {
        return;
    }
    box->SetPos(box->GetPos());
    ui::ScrollBar* bar = box->GetVScrollBar();
    if (bar != nullptr) {
        bar->SetAlpha(255);
    }
}

// ---------------------------------------------------------------------------
// History and links
// ---------------------------------------------------------------------------
void DocsForm::PostNavigate(const std::string& path, bool pushHistory)
{
    if (path.empty()) {
        return;
    }
    m_pendingPath = path;
    m_pendingPush = pushHistory;
    if (m_navigationPending) {
        return;
    }
    m_navigationPending = true;
    // 1 ms is enough: the click handler returns first, and only then is the
    // control that fired it allowed to disappear.
    ui::GlobalManager::Instance().Timer().AddTimer(
        GetWeakFlag(), [this]() { NavigateNow(); }, 1, 1);
}

void DocsForm::NavigateNow()
{
    m_navigationPending = false;
    const std::string path = m_pendingPath;
    const bool push = m_pendingPush;
    m_pendingPath.clear();
    m_pendingPush = false;
    if (path.empty()) {
        return;
    }

    if (push) {
        while (static_cast<int>(m_history.size()) > m_historyIndex + 1) {
            m_history.pop_back();
        }
        m_history.push_back(path);
        m_historyIndex = static_cast<int>(m_history.size()) - 1;
    }

    m_docPath = path;
    RenderSidebar();
    RenderDocument();
    UpdateChrome();
    if (m_pDocScroll != nullptr) {
        m_pDocScroll->SetScrollPosY(0);
    }
}

void DocsForm::OpenLink(const std::string& href)
{
    if (docs::IsWebUrl(href)) {
        OpenExternal(href);
        return;
    }
    const std::string resolved = docs::ResolveLink(m_docPath, href);
    if (resolved.empty()) {
        return;   // an anchor, an image, or a file that is not installed
    }
    PostNavigate(resolved, true);
}

void DocsForm::OpenExternal(const std::string& url)
{
    const std::string quoted = ShellQuote(url);
    // Chromium first, and on the Wayland ozone platform: a link that opened an
    // X11 (Xwayland) window would come up without the compositor's system
    // titlebar, and the compositor's pinyin input could not reach it. Firefox
    // and Epiphany stay as fallbacks for a host with no Chromium installed.
    const std::string command =
        "chrome --ozone-platform=wayland --enable-wayland-ime " + quoted +
        " 2>/dev/null || chromium --ozone-platform=wayland"
        " --enable-wayland-ime " + quoted +
        " 2>/dev/null || firefox " + quoted + " 2>/dev/null || epiphany " +
        quoted + " 2>/dev/null || true";

    pid_t pid = fork();
    if (pid < 0) {
        return;
    }
    if (pid == 0) {
        setsid();
        execl("/bin/sh", "sh", "-c", command.c_str(), static_cast<char*>(nullptr));
        _exit(127);
    }
}

void DocsForm::UpdateChrome()
{
    if (m_pTitle != nullptr) {
        m_pTitle->SetText(U8String(docs::TitleOf(m_docPath)));
    }
    if (m_pPath != nullptr) {
        m_pPath->SetText(U8String(docs::DisplayPath(m_docPath)));
    }
    if (m_pBack != nullptr) {
        m_pBack->SetAttribute("enabled", m_historyIndex > 0 ? "true" : "false");
    }
    if (m_pForward != nullptr) {
        m_pForward->SetAttribute(
            "enabled",
            m_historyIndex + 1 < static_cast<int>(m_history.size()) ? "true" : "false");
    }
}
