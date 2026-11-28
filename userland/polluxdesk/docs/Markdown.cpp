#include "Markdown.h"

#include <cctype>

namespace docs {

namespace {

std::string TrimCopy(const std::string& text)
{
    size_t begin = 0;
    size_t end = text.size();
    while (begin < end && std::isspace(static_cast<unsigned char>(text[begin]))) {
        ++begin;
    }
    while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1]))) {
        --end;
    }
    return text.substr(begin, end - begin);
}

bool IsBlank(const std::string& line)
{
    for (char c : line) {
        if (!std::isspace(static_cast<unsigned char>(c))) {
            return false;
        }
    }
    return true;
}

bool StartsWith(const std::string& text, const char* prefix)
{
    const size_t length = std::char_traits<char>::length(prefix);
    return text.size() >= length && text.compare(0, length, prefix) == 0;
}

/** Fenced code: three backticks or tildes, optionally followed by a language. */
bool IsFence(const std::string& line)
{
    const std::string trimmed = TrimCopy(line);
    return StartsWith(trimmed, "```") || StartsWith(trimmed, "~~~");
}

/** A thematic break: three or more of the same marker, spaces allowed. */
bool IsRule(const std::string& line)
{
    const std::string trimmed = TrimCopy(line);
    if (trimmed.size() < 3) {
        return false;
    }
    const char marker = trimmed[0];
    if (marker != '-' && marker != '*' && marker != '_') {
        return false;
    }
    int count = 0;
    for (char c : trimmed) {
        if (c == marker) {
            ++count;
        } else if (c != ' ') {
            return false;
        }
    }
    return count >= 3;
}

/** "## Heading" -> level 2, text "Heading".  Level 0 means not a heading. */
int HeadingLevel(const std::string& line, std::string& text)
{
    size_t level = 0;
    while (level < line.size() && line[level] == '#') {
        ++level;
    }
    if (level == 0 || level > 6 || level >= line.size() || line[level] != ' ') {
        return 0;
    }
    text = TrimCopy(line.substr(level + 1));
    return static_cast<int>(level);
}

/** "- item", "* item", "+ item", "1. item" or "1) item" after indentation. */
bool ListItem(const std::string& line, std::string& text)
{
    size_t i = 0;
    while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) {
        ++i;
    }
    if (i >= line.size()) {
        return false;
    }
    const char marker = line[i];
    if (marker == '-' || marker == '*' || marker == '+') {
        if (i + 1 < line.size() && line[i + 1] == ' ') {
            text = TrimCopy(line.substr(i + 2));
            return true;
        }
        return false;
    }
    if (std::isdigit(static_cast<unsigned char>(marker))) {
        size_t j = i;
        while (j < line.size() && std::isdigit(static_cast<unsigned char>(line[j]))) {
            ++j;
        }
        if (j + 1 < line.size() && (line[j] == '.' || line[j] == ')') && line[j + 1] == ' ') {
            text = TrimCopy(line.substr(j + 2));
            return true;
        }
    }
    return false;
}

bool IsQuote(const std::string& line)
{
    return !TrimCopy(line).empty() && TrimCopy(line)[0] == '>';
}

std::string QuoteText(const std::string& line)
{
    std::string trimmed = TrimCopy(line);
    if (!trimmed.empty() && trimmed[0] == '>') {
        trimmed.erase(0, 1);
        if (!trimmed.empty() && trimmed[0] == ' ') {
            trimmed.erase(0, 1);
        }
    }
    return TrimCopy(trimmed);
}

/** The "| :--- | ---: |" row that turns the line above it into a table. */
bool IsTableSeparator(const std::string& line)
{
    const std::string trimmed = TrimCopy(line);
    if (trimmed.empty() || trimmed.find('|') == std::string::npos) {
        return false;
    }
    int dashes = 0;
    for (char c : trimmed) {
        if (c == '-') {
            ++dashes;
        } else if (c != '|' && c != ':' && c != ' ' && c != '\t') {
            return false;
        }
    }
    return dashes >= 3;
}

std::vector<std::string> SplitCells(const std::string& line)
{
    std::string trimmed = TrimCopy(line);
    if (!trimmed.empty() && trimmed.front() == '|') {
        trimmed.erase(0, 1);
    }
    if (!trimmed.empty() && trimmed.back() == '|') {
        trimmed.pop_back();
    }

    std::vector<std::string> cells;
    std::string cell;
    for (char c : trimmed) {
        if (c == '|') {
            cells.push_back(TrimCopy(cell));
            cell.clear();
        } else {
            cell += c;
        }
    }
    cells.push_back(TrimCopy(cell));
    return cells;
}

/** True when the line would open a block of its own, so a paragraph has to
 *  stop before it rather than swallow it. */
bool OpensBlock(const std::string& line)
{
    std::string unused;
    return IsBlank(line) || IsFence(line) || IsRule(line) ||
           HeadingLevel(line, unused) != 0 || ListItem(line, unused) ||
           IsQuote(line);
}

}  // namespace

std::string EscapeXml(const std::string& text)
{
    std::string out;
    out.reserve(text.size() + 8);
    for (char c : text) {
        switch (c) {
        case '&':  out += "&amp;";  break;
        case '<':  out += "&lt;";   break;
        case '>':  out += "&gt;";   break;
        case '"':  out += "&quot;"; break;
        default:   out += c;        break;
        }
    }
    return out;
}

namespace {

std::string InlineRange(const std::string& text, size_t begin, size_t end,
                        const std::string& codeColour)
{
    std::string out;
    size_t i = begin;
    while (i < end) {
        const char c = text[i];

        // `code`
        if (c == '`') {
            const size_t close = text.find('`', i + 1);
            if (close != std::string::npos && close < end) {
                out += "<font color=\"";
                out += codeColour;
                out += "\">";
                out += EscapeXml(text.substr(i + 1, close - i - 1));
                out += "</font>";
                i = close + 1;
                continue;
            }
        }

        // **bold**
        if (c == '*' && i + 1 < end && text[i + 1] == '*') {
            const size_t close = text.find("**", i + 2);
            if (close != std::string::npos && close + 2 <= end && close > i + 2) {
                out += "<b>";
                out += InlineRange(text, i + 2, close, codeColour);
                out += "</b>";
                i = close + 2;
                continue;
            }
        }

        // *italic* -- deliberately not "_", because half the identifiers in
        // these documents are snake_case and would turn into italics.
        if (c == '*') {
            const size_t close = text.find('*', i + 1);
            if (close != std::string::npos && close < end && close > i + 1) {
                out += "<i>";
                out += InlineRange(text, i + 1, close, codeColour);
                out += "</i>";
                i = close + 1;
                continue;
            }
        }

        // [label](target)
        if (c == '[') {
            const size_t mid = text.find("](", i + 1);
            if (mid != std::string::npos && mid < end) {
                const size_t close = text.find(')', mid + 2);
                if (close != std::string::npos && close < end) {
                    const std::string label = text.substr(i + 1, mid - i - 1);
                    const std::string target =
                        TrimCopy(text.substr(mid + 2, close - mid - 2));
                    out += "<a href=\"";
                    out += EscapeXml(target);
                    out += "\">";
                    out += InlineRange(label, 0, label.size(), codeColour);
                    out += "</a>";
                    i = close + 1;
                    continue;
                }
            }
        }

        size_t j = i;
        while (j < end && text[j] != '`' && text[j] != '*' && text[j] != '[') {
            ++j;
        }
        if (j == i) {
            ++j;   // an unpaired marker is just a character
        }
        out += EscapeXml(text.substr(i, j - i));
        i = j;
    }
    return out;
}

}  // namespace

std::string InlineMarkup(const std::string& text,
                         const std::string& linkColour,
                         const std::string& codeColour)
{
    (void)linkColour;   // links get the theme's own link colour from RichText
    return InlineRange(text, 0, text.size(), codeColour);
}

std::vector<Block> ParseMarkdown(const std::string& markdown)
{
    std::vector<std::string> lines;
    {
        std::string line;
        for (char c : markdown) {
            if (c == '\n') {
                lines.push_back(line);
                line.clear();
            } else if (c != '\r') {
                line += c;
            }
        }
        if (!line.empty()) {
            lines.push_back(line);
        }
    }

    std::vector<Block> blocks;
    size_t i = 0;
    while (i < lines.size()) {
        const std::string& line = lines[i];

        if (IsBlank(line)) {
            // One spacer between blocks is enough; runs of blank lines are
            // what the source uses to make the file readable, not content.
            if (!blocks.empty() && blocks.back().kind != BlockKind::Spacer) {
                Block spacer;
                spacer.kind = BlockKind::Spacer;
                blocks.push_back(spacer);
            }
            ++i;
            continue;
        }

        if (IsFence(line)) {
            Block block;
            block.kind = BlockKind::Code;
            ++i;
            while (i < lines.size() && !IsFence(lines[i])) {
                if (!block.text.empty()) {
                    block.text += "\n";
                }
                block.text += lines[i];
                ++i;
            }
            if (i < lines.size()) {
                ++i;   // closing fence
            }
            blocks.push_back(block);
            continue;
        }

        std::string heading;
        const int level = HeadingLevel(line, heading);
        if (level != 0) {
            Block block;
            block.kind = BlockKind::Heading;
            block.level = level;
            block.text = heading;
            blocks.push_back(block);
            ++i;
            continue;
        }

        if (IsRule(line)) {
            Block block;
            block.kind = BlockKind::Rule;
            blocks.push_back(block);
            ++i;
            continue;
        }

        // Table: a pipe row immediately followed by the separator row.
        if (line.find('|') != std::string::npos && i + 1 < lines.size() &&
            IsTableSeparator(lines[i + 1])) {
            Block block;
            block.kind = BlockKind::Table;
            block.rows.push_back(SplitCells(line));
            i += 2;   // header + separator
            while (i < lines.size() && lines[i].find('|') != std::string::npos &&
                   !IsBlank(lines[i]) && !OpensBlock(lines[i])) {
                block.rows.push_back(SplitCells(lines[i]));
                ++i;
            }
            blocks.push_back(block);
            continue;
        }

        std::string item;
        if (ListItem(line, item)) {
            Block block;
            block.kind = BlockKind::Bullets;
            block.items.push_back(item);
            ++i;
            while (i < lines.size()) {
                std::string next;
                if (ListItem(lines[i], next)) {
                    block.items.push_back(next);
                    ++i;
                    continue;
                }
                // A wrapped continuation line belongs to the item above.
                if (!IsBlank(lines[i]) && !OpensBlock(lines[i]) &&
                    (lines[i][0] == ' ' || lines[i][0] == '\t')) {
                    block.items.back() += " ";
                    block.items.back() += TrimCopy(lines[i]);
                    ++i;
                    continue;
                }
                break;
            }
            blocks.push_back(block);
            continue;
        }

        if (IsQuote(line)) {
            Block block;
            block.kind = BlockKind::Quote;
            block.text = QuoteText(line);
            ++i;
            while (i < lines.size() && IsQuote(lines[i])) {
                block.text += " ";
                block.text += QuoteText(lines[i]);
                ++i;
            }
            blocks.push_back(block);
            continue;
        }

        // Everything else is a paragraph, soft-wrapped as Markdown intends:
        // the source breaks lines for readability, not for display.
        Block block;
        block.kind = BlockKind::Paragraph;
        block.text = TrimCopy(line);
        ++i;
        while (i < lines.size() && !OpensBlock(lines[i]) &&
               !(lines[i].find('|') != std::string::npos && i + 1 < lines.size() &&
                 IsTableSeparator(lines[i + 1]))) {
            block.text += " ";
            block.text += TrimCopy(lines[i]);
            ++i;
        }
        blocks.push_back(block);
    }

    while (!blocks.empty() && blocks.back().kind == BlockKind::Spacer) {
        blocks.pop_back();
    }
    return blocks;
}

}  // namespace docs
