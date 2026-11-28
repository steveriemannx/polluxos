#ifndef POLLUXOS_DOCS_DOCSFORM_H_
#define POLLUXOS_DOCS_DOCSFORM_H_

// dui
#include "dui/dui.h"

#include "DocsData.h"
#include "Markdown.h"
#include "PolluxSettings.h"

#include <string>
#include <vector>

/** PolluxOS 说明 -- the desktop's own document browser.
 *
 *  The Help menu used to open the README by running `cat` in a terminal, which
 *  turned a formatted document into a wall of Markdown and asked the reader to
 *  press Enter to get rid of it.  This window is what that menu opens instead:
 *  a sidebar of the documents that are actually installed, and a page rendered
 *  from the Markdown -- headings, lists, fenced code, quotes and pipe tables.
 *
 *  It is a browser in the small sense: Back and Forward over the pages that
 *  were visited, and links between documents open in place.  Web links are
 *  handed to the system browser; nothing is fetched over the network here.
 *
 *  Appearance follows the desktop settings file, like the disk manager: the
 *  settings mtime is polled once a second and a change rebuilds the tree
 *  between ticks, never inside a click handler.
 */
class DocsForm : public ui::WindowImplBase
{
    typedef ui::WindowImplBase BaseClass;

public:
    DocsForm();
    virtual ~DocsForm() override;

    virtual U8String GetSkinFolder() override;
    virtual U8String GetSkinFile() override;
    virtual void GetCreateWindowAttributes(ui::WindowCreateAttributes& attrs) override;
    virtual void OnInitWindow() override;

    /** argv[1], when present, is the document to open first. */
    void SetStartDocument(const std::string& path) { m_startDocument = path; }

private:
    struct Palette
    {
        std::string windowBg;
        std::string sidebarBg;
        std::string headerBg;
        std::string hairline;
        std::string textStrong;
        std::string textBody;
        std::string textHint;
        std::string accent;
        std::string selection;
        std::string cardBg;
        std::string cardBorder;
        std::string codeBg;
        std::string codeBorder;
        std::string codeText;
        std::string quoteBar;
        std::string link;
        std::string linkHover;
    };

    void ApplyAppearance();
    void BuildUi();
    void BuildHeader(ui::VBox* pRoot);
    void BuildBody(ui::VBox* pRoot);
    void BuildSidebar(ui::HBox* pParent);
    void BuildContent(ui::HBox* pParent);
    void RebuildUi();

    void RenderSidebar();
    void RenderDocument();

    void RenderHeading(ui::VBox* pParent, const docs::Block& block, bool first);
    void RenderParagraph(ui::VBox* pParent, const std::string& text);
    void RenderBullets(ui::VBox* pParent, const std::vector<std::string>& items);
    void RenderCode(ui::VBox* pParent, const std::string& text);
    void RenderQuote(ui::VBox* pParent, const std::string& text);
    void RenderRule(ui::VBox* pParent);
    void RenderTable(ui::VBox* pParent, const std::vector<std::vector<std::string>>& rows);
    void RenderMessage(const std::string& text);

    ui::Label* AddLabel(ui::Box* parent, const std::string& text,
                        const std::string& font, const std::string& colour,
                        const std::string& width, const std::string& height,
                        const std::string& margin);
    ui::RichText* AddRichText(ui::Box* parent, const std::string& markup,
                              const std::string& font, const std::string& colour,
                              const std::string& margin);
    ui::ButtonHBox* AddDocRow(ui::Box* parent, const std::string& title,
                              const std::string& path, bool selected);
    void SetRadius(ui::Control* control, int radius, bool interactive);
    void SetAllStateColors(ui::Control* control, const std::string& colour);
    void PrepareScrollBox(ui::VScrollBox* box);
    void SyncScrollRange(ui::VScrollBox* box);

    /** Defer navigation until the click that asked for it has returned: the
     *  click comes from a control inside the tree the navigation replaces, and
     *  AttachBox/RemoveAllItems delete that tree synchronously. */
    void PostNavigate(const std::string& path, bool pushHistory);
    void NavigateNow();

    void OpenLink(const std::string& href);
    void OpenExternal(const std::string& url);
    void UpdateChrome();

    ui::VScrollBox* m_pSidebarScroll = nullptr;
    ui::VScrollBox* m_pDocScroll = nullptr;
    ui::VBox* m_pDocBox = nullptr;
    ui::Label* m_pTitle = nullptr;
    ui::Label* m_pPath = nullptr;
    ui::Button* m_pBack = nullptr;
    ui::Button* m_pForward = nullptr;

    Palette m_pal;
    pollux::Settings m_settings;
    unsigned long long m_settingsMtime = 0;
    int32_t m_timerId = 0;

    std::vector<docs::DocEntry> m_catalog;
    std::string m_docPath;
    std::string m_startDocument;
    std::vector<std::string> m_history;
    int m_historyIndex = -1;

    std::string m_pendingPath;
    bool m_pendingPush = false;
    bool m_navigationPending = false;
};

#endif  // POLLUXOS_DOCS_DOCSFORM_H_
