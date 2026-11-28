#pragma once

// A small Markdown reader, just big enough for the documentation the PolluxOS
// desktop ships with.
//
// The output is not a DOM and there is no renderer in here: ParseMarkdown()
// turns the file into the handful of block shapes the docs window draws
// (headings, paragraphs, lists, fenced code, quotes, rules, pipe tables), and
// InlineMarkup() turns one line of inline Markdown into the markup dui's
// RichText control understands.  Anything outside that subset -- HTML blocks,
// footnotes, reference links -- comes through as plain text rather than
// disappearing.

#include <string>
#include <vector>

namespace docs {

enum class BlockKind
{
    Heading,
    Paragraph,
    Bullets,
    Code,
    Quote,
    Rule,
    Table,
    Spacer,
};

struct Block
{
    BlockKind kind = BlockKind::Paragraph;

    // Heading level, 1-6.  Unused by the other kinds.
    int level = 0;

    // Paragraph, quote and code text.  Code keeps its line breaks.
    std::string text;

    // Bullet items, one per list entry, in document order.
    std::vector<std::string> items;

    // Table rows, first row is the header.  Cells are trimmed and unescaped
    // from their pipe syntax.
    std::vector<std::vector<std::string>> rows;
};

/** Split Markdown into blocks.  Unknown constructs stay as text. */
std::vector<Block> ParseMarkdown(const std::string& markdown);

/** Convert one run of inline Markdown (bold, italic, code, links) to RichText
 *  markup.  `linkColour` and `codeColour` are ARGB hex strings, because dui's
 *  RichText only accepts literal colours. */
std::string InlineMarkup(const std::string& text,
                         const std::string& linkColour,
                         const std::string& codeColour);

/** Escape the three characters that would otherwise be read as markup. */
std::string EscapeXml(const std::string& text);

}  // namespace docs
