#pragma once

// The PolluxOS input method: a pinyin input source for dui text fields.
//
// Why this lives in polluxdesk and not in the compositor: the wlroots session
// sends key events straight to the focused client, and Wayland's text-input
// protocol -- the channel a system-wide IME uses to sit between a keyboard and
// an application -- is not implemented by dui's Wayland backend.  Rather than
// pretend, the input method is part of the text control: ImeRichEdit is a
// ui::RichEdit that composes pinyin before the field ever sees a Latin letter.
// It therefore works in every PolluxOS window that uses the field, needs no
// daemon, and has no service to start.  Windows that use their own toolkit
// (the wayst terminal, for example) do not get it.
//
// Behaviour, matching what people expect from a Chinese IME on macOS:
//   * type letters            -> the letters gather in a candidate strip;
//   * Space / Return          -> commit the selected candidate;
//   * 1..9                    -> commit that candidate on this page;
//   * + / = / PageDown        -> next page of candidates;
//   * - / PageUp              -> previous page;
//   * Tab / Right arrow       -> move to the next candidate (wrapping, and
//                                following it onto the next page);
//   * Backspace               -> drop the last letter (or the strip at 1 letter);
//   * Escape                  -> drop the composition, nothing is inserted;
//   * Ctrl+Space              -> switch between 拼音 and English (ABC), and the
//                                choice is written to settings.conf so the whole
//                                desktop follows within a second;
//   * any other key           -> commit the selection, then let the key through,
//                                so punctuation does not get swallowed.
//
// Candidates come from common/PolluxPinyinData.h: an exact word match first,
// then a syllable segmentation of the buffer, e.g. "nihaoma" -> 你好吗.  The
// table keeps up to 90 candidates per buffer and the strip shows nine at a
// time, the way a Chinese IME pages through them.

#include "dui/dui.h"
#include "dui/Utils/StringConvert.h"

#include "PolluxI18n.h"
#include "PolluxPinyinData.h"

#include <algorithm>
#include <cctype>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace pollux {

// ---------------------------------------------------------------------------
// The dictionary
// ---------------------------------------------------------------------------
class PinyinDictionary {
public:
    static const PinyinDictionary& Instance() {
        static PinyinDictionary dictionary;
        return dictionary;
    }

    // Candidates for exactly this pinyin, best first.
    const std::vector<std::string>* Find(const std::string& pinyin) const {
        const auto it = m_entries.find(pinyin);
        return it == m_entries.end() ? nullptr : &it->second;
    }

    bool Knows(const std::string& pinyin) const {
        return m_entries.find(pinyin) != m_entries.end();
    }

    // Candidates for a buffer: an exact word match when there is one, then the
    // best syllable-by-syllable reading ("nihao" also offers 你好 from 你+好).
    std::vector<std::string> Candidates(const std::string& buffer,
                                        int limit) const {
        std::vector<std::string> out;
        auto add = [&out, limit](const std::string& text) {
            if (text.empty() || static_cast<int>(out.size()) >= limit) {
                return;
            }
            for (const std::string& existing : out) {
                if (existing == text) {
                    return;
                }
            }
            out.push_back(text);
        };

        if (const std::vector<std::string>* exact = Find(buffer)) {
            for (const std::string& text : *exact) {
                add(text);
            }
        }

        // Syllable segmentation.  The fewest pieces win, and on a tie the
        // longest piece from the earliest position: that is what makes
        // "jintiantianqi" 今天+天气 rather than 进+天体+暗器, and "nihaoma"
        // 你好+吗 rather than 你+好+吗.
        const std::vector<std::string> parts = Segment(buffer);
        if (!parts.empty()) {
            std::string joined;
            for (const std::string& part : parts) {
                const std::vector<std::string>* entry = Find(part);
                if (entry == nullptr || entry->empty()) {
                    joined.clear();
                    break;
                }
                joined += entry->front();
            }
            add(joined);
        }
        return out;
    }

private:
    PinyinDictionary() {
        const std::string table = kPinyinTable;
        size_t at = 0;
        while (at < table.size()) {
            size_t end = table.find('\n', at);
            if (end == std::string::npos) {
                end = table.size();
            }
            const std::string line = table.substr(at, end - at);
            at = end + 1;
            const size_t equals = line.find('=');
            if (equals == std::string::npos || equals == 0) {
                continue;
            }
            const std::string key = line.substr(0, equals);
            std::vector<std::string>& entry = m_entries[key];
            size_t pos = equals + 1;
            while (pos < line.size()) {
                while (pos < line.size() && line[pos] == ' ') {
                    ++pos;
                }
                size_t next = line.find(' ', pos);
                if (next == std::string::npos) {
                    next = line.size();
                }
                if (next > pos) {
                    entry.push_back(line.substr(pos, next - pos));
                }
                pos = next;
            }
        }
    }

    // Cover the whole buffer with dictionary keys, fewest pieces first.
    std::vector<std::string> Segment(const std::string& buffer) const {
        const size_t n = buffer.size();
        if (n == 0 || n > 24) {
            return {};
        }
        constexpr size_t kInf = 1000;
        // Keys run up to 24 letters ("jintiantianqi"), so a piece shorter than
        // that would never match 今天 and the split fell back to single
        // syllables.
        constexpr size_t kMaxPiece = 24;
        std::vector<size_t> best(n + 1, kInf);
        std::vector<size_t> from(n + 1, 0);
        best[0] = 0;
        for (size_t i = 0; i < n; ++i) {
            if (best[i] >= kInf) {
                continue;
            }
            for (size_t len = kMaxPiece; len >= 1; --len) {
                if (i + len > n) {
                    continue;
                }
                const std::string piece = buffer.substr(i, len);
                if (!Knows(piece)) {
                    continue;
                }
                // Strictly fewer pieces, or the same count reached with a
                // longer piece at an earlier position: the first writer wins
                // ties, and the length loop tries long pieces first.  The
                // compositor's C copy of this loop does the same.
                if (best[i] + 1 < best[i + len]) {
                    best[i + len] = best[i] + 1;
                    from[i + len] = len;
                }
            }
        }
        if (best[n] >= kInf) {
            return {};
        }
        std::vector<std::string> parts;
        size_t at = n;
        while (at > 0) {
            const size_t len = from[at];
            if (len == 0) {
                return {};
            }
            parts.insert(parts.begin(), buffer.substr(at - len, len));
            at -= len;
        }
        return parts;
    }

    std::unordered_map<std::string, std::vector<std::string>> m_entries;
};

// ---------------------------------------------------------------------------
// Width estimates
// ---------------------------------------------------------------------------
inline int ImeTextWidth(const std::string& text, int fontPx) {
    // Not a measuring pass: the candidate strip only has to be wide enough
    // that nothing clips, and an over-estimate costs a few pixels.
    int width = 0;
    for (size_t i = 0; i < text.size();) {
        const unsigned char ch = static_cast<unsigned char>(text[i]);
        if (ch < 0x80) {
            width += fontPx / 2 + 1;
            ++i;
        } else {
            width += fontPx;
            if ((ch & 0xE0) == 0xC0) i += 2;
            else if ((ch & 0xF0) == 0xE0) i += 3;
            else i += 4;
        }
    }
    return width;
}

// ---------------------------------------------------------------------------
// The text field
// ---------------------------------------------------------------------------
class ImeRichEdit : public ui::RichEdit {
public:
    explicit ImeRichEdit(ui::Window* window) : ui::RichEdit(window) {}

    // Called after Ctrl+Space (or a settings change) with the new state.
    std::function<void(bool pinyin)> onSourceChanged;

protected:
    bool OnKeyDown(const ui::EventArgs& msg) override {
        using ui::ModifierKey;
        const bool control = (msg.modifierKey & ModifierKey::kControl) != 0;
        const bool alt = (msg.modifierKey & ModifierKey::kAlt) != 0;
        const bool win = (msg.modifierKey & ModifierKey::kWin) != 0;

        if (control && msg.vkCode == ui::kVK_SPACE) {
            const bool nowPinyin = !ImeInputEnabled();
            SetImeInputEnabled(nowPinyin);
            Cancel();
            if (onSourceChanged) {
                onSourceChanged(nowPinyin);
            }
            return true;
        }

        const bool usable = ImeInputEnabled() && !IsPasswordMode() &&
                            !IsReadOnly() && IsEnabled() &&
                            (msg.modifierKey & ModifierKey::kIsSystemKey) == 0;
        if (!usable || control || alt || win) {
            if (!m_buffer.empty()) {
                Cancel();
            }
            return ui::RichEdit::OnKeyDown(msg);
        }

        // Shift is the first half of '+', the page key: letting it fall through
        // to the switch below would commit the word before the '=' arrived,
        // which is why paging felt broken.
        if (msg.vkCode == ui::kVK_SHIFT || msg.vkCode == ui::kVK_CAPITAL) {
            return true;
        }

        if (msg.vkCode >= ui::kVK_A && msg.vkCode <= ui::kVK_Z) {
            m_buffer.push_back(static_cast<char>(
                std::tolower(static_cast<int>(msg.vkCode))));
            RefreshCandidates();
            return true;
        }

        if (m_buffer.empty()) {
            return ui::RichEdit::OnKeyDown(msg);
        }

        switch (msg.vkCode) {
        case ui::kVK_SPACE:
        case ui::kVK_RETURN:
            CommitSelected();
            return true;
        case ui::kVK_BACK:
            m_buffer.pop_back();
            if (m_buffer.empty()) {
                Cancel();
            } else {
                RefreshCandidates();
            }
            return true;
        case ui::kVK_TAB:
        case ui::kVK_RIGHT:
            if (!m_candidates.empty()) {
                m_selected = (m_selected + 1) %
                             static_cast<int>(m_candidates.size());
                ShowCandidates();
            }
            return true;
        // Paging.  Both the '=' key and Shift+'=' (which is '+') arrive as
        // kVK_OEM_PLUS, and the keypad keys as kVK_ADD/SUBTRACT.
        case ui::kVK_OEM_PLUS:
        case ui::kVK_ADD:
        case ui::kVK_NEXT:
            NextPage();
            return true;
        case ui::kVK_OEM_MINUS:
        case ui::kVK_SUBTRACT:
        case ui::kVK_PRIOR:
            PrevPage();
            return true;
        case ui::kVK_ESCAPE:
            Cancel();
            return true;
        default:
            break;
        }
        if (msg.vkCode >= ui::kVK_1 && msg.vkCode <= ui::kVK_9) {
            const int index = PageStart() + (msg.vkCode - ui::kVK_1);
            if (index < static_cast<int>(m_candidates.size())) {
                Commit(m_candidates[index]);
            }
            return true;
        }

        // Punctuation, arrows, shortcuts: finish the word first and then let
        // the key behave normally.
        CommitSelected();
        return ui::RichEdit::OnKeyDown(msg);
    }

    bool OnChar(const ui::EventArgs& msg) override {
        // The Wayland input layer sends the keysym as text right after the
        // key event.  While composing, that Latin letter must not reach the
        // field; the key handler has already put it in the pinyin buffer.
        if (!m_buffer.empty()) {
            return true;
        }
        return ui::RichEdit::OnChar(msg);
    }

    bool OnKillFocus(const ui::EventArgs& msg) override {
        Cancel();
        return ui::RichEdit::OnKillFocus(msg);
    }

    bool OnWindowKillFocus(const ui::EventArgs& msg) override {
        Cancel();
        return ui::RichEdit::OnWindowKillFocus(msg);
    }

private:
    // Nine candidates fit the strip; the rest live on further pages, which is
    // why the table keeps a deep list for one syllable instead of nine words.
    static constexpr int kPageSize = 9;
    static constexpr int kMaxCandidates = 90;

    void RefreshCandidates() {
        // The buffer changed, so start again at the first page and the first
        // candidate; a page left over from the previous buffer would point at
        // words that are no longer offered.
        m_candidates = PinyinDictionary::Instance().Candidates(
            m_buffer, kMaxCandidates);
        m_selected = 0;
        ShowCandidates();
    }

    int PageStart() const { return (m_selected / kPageSize) * kPageSize; }

    int PageCount() const {
        return (static_cast<int>(m_candidates.size()) + kPageSize - 1) /
               kPageSize;
    }

    void NextPage() {
        if (m_candidates.empty()) {
            return;
        }
        const int page = m_selected / kPageSize;
        if (page + 1 < PageCount()) {
            m_selected = (page + 1) * kPageSize;
            ShowCandidates();
        }
    }

    void PrevPage() {
        if (m_candidates.empty()) {
            return;
        }
        const int page = m_selected / kPageSize;
        if (page > 0) {
            m_selected = (page - 1) * kPageSize;
            ShowCandidates();
        }
    }

    void CommitSelected() {
        if (m_candidates.empty()) {
            // Nothing matched: commit the letters instead of swallowing them,
            // so a typo costs an edit rather than a silent loss.
            if (!m_buffer.empty()) {
                Commit(m_buffer);
            } else {
                Cancel();
            }
            return;
        }
        Commit(m_candidates[m_selected]);
    }

    void Commit(const std::string& text) {
        const std::string chosen = text;
        Cancel();
        if (chosen.empty()) {
            return;
        }
        // Feed the word through the same path as a typed character.  A direct
        // ReplaceSel() updates the text data but leaves the control's line
        // cache stale, which showed up as "the word is in the document but
        // not on screen"; OnInputChar() is also the path the control was
        // written for ("for Chinese input, the candidate word is entered at
        // once").
        const std::wstring wide = ui::StringConvert::TToWString(chosen);
        if (wide.empty()) {
            return;
        }
        ui::EventArgs msg;
        msg.eventType = ui::kEventChar;
        msg.vkCode = ui::kVK_None;
        msg.modifierKey = 0;
        msg.wParam = reinterpret_cast<WPARAM>(
            const_cast<std::wstring::value_type*>(wide.c_str()));
        msg.lParam = static_cast<LPARAM>(wide.size());
        ui::RichEdit::OnChar(msg);
        Invalidate();
    }

    void Cancel() {
        m_buffer.clear();
        m_candidates.clear();
        m_selected = 0;
        HideCandidates();
    }

    // -- the candidate strip ------------------------------------------------
    // A floating box added to the window root, like the shell's menus: it is
    // painted above the control tree, positioned just under the text field and
    // removed (not just hidden) when the composition ends.
    void ShowCandidates() {
        HideCandidates();
        ui::Window* window = GetWindow();
        if (window == nullptr || window->GetRoot() == nullptr) {
            return;
        }

        const std::string accent = "#FF0A84FF";
        auto panelOwner = std::make_unique<ui::HBox>(window);
        ui::HBox* panel = panelOwner.get();
        panel->SetFloat(true);
        panel->SetKeepFloatPos(true);
        panel->SetBkColor("#F7FFFFFF");
        panel->SetBorderColor("#33000000");
        panel->SetAttribute("border_size", "1");
        panel->SetAttribute("border_round", "9,9");
        panel->SetStateColorRound(ui::kControlStateNormal,
                                  ui::UiSize(9, 9), false);
        panel->SetAttribute("padding", "10,0,10,0");
        panel->SetAttribute("height", "34");
        // Add first, position last: a float control keeps the position it is
        // given after it has a parent, but the first arrange pass resets one
        // that was positioned before it was added.
        if (!window->GetRoot()->AddOwnedItem(std::move(panelOwner))) {
            return;
        }
        panel->SetVisible(false);

        int width = 22;

        auto bufferOwner = std::make_unique<ui::Label>(window);
        ui::Label* buffer = bufferOwner.get();
        buffer->SetText(m_buffer);
        buffer->SetFontId("system_bold_14");
        buffer->SetStateTextColor(ui::kControlStateNormal, "#FF3C3C43");
        buffer->SetAttribute("height", "22");
        buffer->SetAttribute("valign", "center");
        const int bufferWidth = ImeTextWidth(m_buffer, 14) + 4;
        buffer->SetAttribute("width", std::to_string(bufferWidth));
        buffer->SetAttribute("margin", "0,0,6,0");
        buffer->SetMouseEnabled(false);
        panel->AddOwnedItem(std::move(bufferOwner));
        width += bufferWidth + 10;

        // One page at a time.  The number under each candidate is its position
        // on this page, so "3" always chooses the third thing visible.
        const int first = PageStart();
        const int last = std::min(first + kPageSize,
                                  static_cast<int>(m_candidates.size()));
        for (int i = first; i < last; ++i) {
            const std::string label =
                std::to_string(i - first + 1) + " " + m_candidates[i];
            auto itemOwner = std::make_unique<ui::Label>(window);
            ui::Label* item = itemOwner.get();
            item->SetText(label);
            item->SetFontId("system_14");
            item->SetAttribute("height", "26");
            item->SetAttribute("valign", "center");
            const int itemWidth = ImeTextWidth(label, 14) + 14;
            item->SetAttribute("width", std::to_string(itemWidth));
            item->SetAttribute("text_align", "hcenter,vcenter");
            item->SetAttribute("margin", "0,0,2,0");
            item->SetMouseEnabled(false);
            if (i == m_selected) {
                item->SetBkColor(accent);
                item->SetStateTextColor(ui::kControlStateNormal, "#FFFFFFFF");
                item->SetAttribute("border_round", "6,6");
                item->SetStateColorRound(ui::kControlStateNormal,
                                         ui::UiSize(6, 6), false);
            } else {
                item->SetStateTextColor(ui::kControlStateNormal, "#FF3C3C43");
            }
            panel->AddOwnedItem(std::move(itemOwner));
            width += itemWidth + 2;
        }

        // "2/5 +", so paging is discoverable without a manual; the arrow
        // follows the page the user is on instead of always promising more.
        if (PageCount() > 1) {
            const int page = m_selected / kPageSize + 1;
            const int pages = PageCount();
            std::string hint = std::to_string(page) + "/" + std::to_string(pages);
            hint += page < pages ? " +" : " -";

            auto pageLabelOwner = std::make_unique<ui::Label>(window);
            ui::Label* pageLabel = pageLabelOwner.get();
            pageLabel->SetText(hint);
            pageLabel->SetFontId("system_12");
            pageLabel->SetStateTextColor(ui::kControlStateNormal, "#FF8E8E93");
            pageLabel->SetAttribute("height", "22");
            pageLabel->SetAttribute("valign", "center");
            const int hintWidth = ImeTextWidth(hint, 12) + 8;
            pageLabel->SetAttribute("width", std::to_string(hintWidth));
            pageLabel->SetAttribute("margin", "6,0,0,0");
            pageLabel->SetMouseEnabled(false);
            panel->AddOwnedItem(std::move(pageLabelOwner));
            width += hintWidth + 6;
        }

        // Keep the strip on screen: a narrow window gets a clipped strip
        // rather than a strip whose right half is outside the surface.
        ui::UiRect client;
        window->GetClientRect(client);
        if (client.Width() > 80 && width > client.Width() - 16) {
            width = client.Width() - 16;
        }
        const ui::UiRect field = GetPos();
        int x = field.left;
        int y = field.bottom + 6;
        const int height = 34;
        if (y + height > client.bottom - 4) {
            y = field.top - height - 6;
        }
        if (x + width > client.right - 8) {
            x = client.right - width - 8;
        }
        if (x < 8) {
            x = 8;
        }
        if (y < 4) {
            y = 4;
        }
        panel->SetPaintOrder(200);
        panel->SetPos(ui::UiRect(x, y, x + width, y + height));
        panel->SetVisible(true);
        panel->Invalidate();
        m_pPanel = panel;
    }

    void HideCandidates() {
        if (m_pPanel == nullptr) {
            return;
        }
        ui::Window* window = GetWindow();
        if (window != nullptr && window->GetRoot() != nullptr) {
            // Detach first: the returned owner destroys the strip after the
            // container has dropped every reference to it.
            std::unique_ptr<ui::Control> detached =
                window->GetRoot()->DetachOwnedItem(m_pPanel);
            detached.reset();
        }
        m_pPanel = nullptr;
    }

    ui::HBox*  m_pPanel = nullptr;
    std::string m_buffer;
    std::vector<std::string> m_candidates;
    int m_selected = 0;
};

// Turn the saved input source into the state of a freshly created field.
inline void ApplySavedInputSource() {
    ImeInputEnabled();   // refresh the process-wide cache
}

}  // namespace pollux
