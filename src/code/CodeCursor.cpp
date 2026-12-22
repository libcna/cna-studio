// SPDX-License-Identifier: MS-PL
#include "CNA/Studio/Code/CodeCursor.hpp"

#include <algorithm>
#include <utility>
#include <vector>

namespace CNA::Studio
{
    namespace
    {
        constexpr std::string_view kBlank = " \t";

        std::size_t indentBytes(const std::string& line)
        {
            const std::size_t at = line.find_first_not_of(kBlank);
            return at == std::string::npos ? line.size() : at;
        }

        enum class Kind { Blank, Word, Other };
        Kind kindOf(char c)
        {
            if (c == ' ' || c == '\t') { return Kind::Blank; }
            const auto u = static_cast<unsigned char>(c);
            const bool word = (u >= '0' && u <= '9') || (u >= 'A' && u <= 'Z') || (u >= 'a' && u <= 'z') || u == '_' || u >= 0x80;
            return word ? Kind::Word : Kind::Other;
        }
    }

    TextRange CodeCursor::selection() const
    {
        const TextPosition a = caret(), b = anchor();
        return {std::min(a, b), std::max(a, b)};
    }

    void CodeCursor::place(TextPosition at, bool extend)
    {
        caret_ = document_.clamp(at);
        if (!extend) { anchor_ = caret_; }
        column_.reset();
    }

    void CodeCursor::select(const TextRange& range)
    {
        anchor_ = document_.clamp(range.start);
        caret_ = document_.clamp(range.end);
        column_.reset();
    }

    void CodeCursor::selectLine(std::size_t line)
    {
        const bool last = line + 1 >= document_.lineCount();
        select({{line, 0}, last ? document_.end() : TextPosition{line + 1, 0}});
    }

    TextPosition CodeCursor::wordEdge(TextPosition at, bool right) const
    {
        const std::string* line = &document_.line(at.line);
        if (right)
        {
            if (at.byte >= line->size()) { return at.line + 1 < document_.lineCount() ? TextPosition{at.line + 1, 0} : at; }
            const Kind kind = kindOf((*line)[at.byte]);
            while (at.byte < line->size() && kindOf((*line)[at.byte]) == kind) { ++at.byte; }
            while (at.byte < line->size() && kindOf((*line)[at.byte]) == Kind::Blank) { ++at.byte; }
            return at;
        }
        if (at.byte == 0) { return at.line > 0 ? TextPosition{at.line - 1, document_.line(at.line - 1).size()} : at; }
        while (at.byte > 0 && kindOf((*line)[at.byte - 1]) == Kind::Blank) { --at.byte; }
        if (at.byte == 0) { return at; }
        const Kind kind = kindOf((*line)[at.byte - 1]);
        while (at.byte > 0 && kindOf((*line)[at.byte - 1]) == kind) { --at.byte; }
        return at;
    }

    void CodeCursor::move(CodeMotion motion, bool extend, std::size_t page)
    {
        const TextPosition at = caret();
        const TextRange chosen = selection();
        const auto vertical = [&](std::size_t lines, bool down) {
            const std::size_t column = column_ ? *column_ : document_.visualColumn(at, kTabWidth);
            const std::size_t last = document_.lineCount() - 1;
            TextPosition to;
            if (down) { to = at.line == last ? document_.end() : document_.fromVisual(std::min(last, at.line + lines), column, kTabWidth); }
            else { to = at.line == 0 ? TextPosition{} : document_.fromVisual(at.line - std::min(at.line, lines), column, kTabWidth); }
            place(to, extend);
            column_ = column;
        };
        switch (motion)
        {
            case CodeMotion::Left: place(!extend && !chosen.isEmpty() ? chosen.start : document_.previous(at), extend); break;
            case CodeMotion::Right: place(!extend && !chosen.isEmpty() ? chosen.end : document_.next(at), extend); break;
            case CodeMotion::WordLeft: place(wordEdge(at, false), extend); break;
            case CodeMotion::WordRight: place(wordEdge(at, true), extend); break;
            case CodeMotion::Up: vertical(1, false); break;
            case CodeMotion::Down: vertical(1, true); break;
            case CodeMotion::PageUp: vertical(std::max<std::size_t>(page, 1), false); break;
            case CodeMotion::PageDown: vertical(std::max<std::size_t>(page, 1), true); break;
            case CodeMotion::LineStart:
            {
                // First to where the code begins, then to the edge.
                const std::size_t code = indentBytes(document_.line(at.line));
                place({at.line, at.byte == code ? 0 : code}, extend);
                break;
            }
            case CodeMotion::LineEnd: place({at.line, document_.line(at.line).size()}, extend); break;
            case CodeMotion::DocumentStart: place({}, extend); break;
            case CodeMotion::DocumentEnd: place(document_.end(), extend); break;
        }
    }

    void CodeCursor::replaceSelection(std::string_view text, bool typing) { settle(document_.replace(selection(), text, typing)); }

    void CodeCursor::type(std::string_view text)
    {
        const TextPosition at = selection().start;
        const std::string& line = document_.line(at.line);
        if (text == "}" && !hasSelection() && at.byte > 0 && indentBytes(line) >= at.byte)
        {
            const std::size_t column = document_.visualColumn(at, kTabWidth);
            const std::size_t wanted = (column - 1) / kTabWidth * kTabWidth;
            settle(document_.replace({document_.fromVisual(at.line, wanted, kTabWidth), at}, text));
            return;
        }
        replaceSelection(text, !hasSelection());
    }

    void CodeCursor::insert(std::string_view text) { replaceSelection(text, false); }

    void CodeCursor::newLine()
    {
        const TextRange range = selection();
        const std::string& line = document_.line(range.start.line);
        const std::string before = line.substr(0, range.start.byte);
        std::string indent = before.substr(0, indentBytes(before));
        const std::size_t last = before.find_last_not_of(kBlank);
        const bool opens = last != std::string::npos && before[last] == '{';
        const std::string& endLine = document_.line(range.end.line);
        const std::size_t after = endLine.find_first_not_of(kBlank, range.end.byte);
        const bool closes = opens && after != std::string::npos && endLine[after] == '}';
        const std::string deeper = opens ? indent + std::string(kTabWidth, ' ') : indent;
        // Blanks after the caret would add to the new line's indentation.
        const TextPosition end{range.end.line, after == std::string::npos ? endLine.size() : after};
        const TextPosition placed = document_.replace({range.start, end}, "\n" + deeper + (closes ? "\n" + indent : std::string{}));
        settle(closes ? TextPosition{placed.line - 1, deeper.size()} : placed);
    }

    void CodeCursor::backspace(bool word)
    {
        if (hasSelection()) { replaceSelection({}, false); return; }
        const TextPosition at = caret();
        TextPosition from = word ? wordEdge(at, false) : document_.previous(at);
        const std::string& line = document_.line(at.line);
        if (!word && at.byte > 0 && line[at.byte - 1] == ' ' && indentBytes(line) >= at.byte)
        {
            // Spaces that indent go away as they came, a level at a time.
            const std::size_t column = document_.visualColumn(at, kTabWidth);
            from = document_.fromVisual(at.line, (column - 1) / kTabWidth * kTabWidth, kTabWidth);
        }
        settle(document_.replace({from, at}, {}));
    }

    void CodeCursor::erase(bool word)
    {
        if (hasSelection()) { replaceSelection({}, false); return; }
        const TextPosition at = caret();
        settle(document_.replace({at, word ? wordEdge(at, true) : document_.next(at)}, {}));
    }

    std::pair<std::size_t, std::size_t> CodeCursor::selectedLines() const
    {
        const TextRange range = selection();
        // A selection that ends at the start of a line does not touch that line.
        const bool before = range.end.line > range.start.line && range.end.byte == 0;
        return {range.start.line, range.end.line - (before ? 1 : 0)};
    }

    void CodeCursor::indent()
    {
        const auto [first, last] = selectedLines();
        if (!hasSelection() || first == last)
        {
            const TextPosition at = selection().start;
            replaceSelection(std::string(kTabWidth - document_.visualColumn(at, kTabWidth) % kTabWidth, ' '), false);
            return;
        }
        document_.beginGroup();
        for (std::size_t line = first; line <= last; ++line)
        {
            if (!document_.line(line).empty()) { (void)document_.replace({{line, 0}, {line, 0}}, std::string(kTabWidth, ' ')); }
        }
        document_.endGroup();
        select({{first, 0}, {last, document_.line(last).size()}});
    }

    void CodeCursor::unindent()
    {
        const auto [first, last] = selectedLines();
        const bool many = first != last;
        const TextPosition at = caret();
        std::size_t taken = 0;
        document_.beginGroup();
        for (std::size_t line = first; line <= last; ++line)
        {
            const std::string& text = document_.line(line);
            std::size_t bytes = 0;
            while (bytes < std::min(text.size(), kTabWidth) && text[bytes] == ' ') { ++bytes; }
            if (bytes < kTabWidth && bytes < text.size() && text[bytes] == '\t') { ++bytes; }
            if (bytes > 0) { (void)document_.replace({{line, 0}, {line, bytes}}, {}); }
            taken = bytes;
        }
        document_.endGroup();
        if (many) { select({{first, 0}, {last, document_.line(last).size()}}); }
        else { place({at.line, at.byte - std::min(at.byte, taken)}); }
    }

    void CodeCursor::toggleComment()
    {
        const auto [first, last] = selectedLines();
        std::size_t indent = std::string::npos;
        bool all = true;
        for (std::size_t line = first; line <= last; ++line)
        {
            const std::string& text = document_.line(line);
            const std::size_t code = indentBytes(text);
            if (code == text.size()) { continue; }
            indent = std::min(indent, code);
            all = all && text.compare(code, 2, "//") == 0;
        }
        if (indent == std::string::npos) { return; }
        const TextPosition at = caret();
        const bool selected = hasSelection();
        std::ptrdiff_t moved = 0;
        document_.beginGroup();
        for (std::size_t line = first; line <= last; ++line)
        {
            const std::string text = document_.line(line);
            const std::size_t code = indentBytes(text);
            if (code == text.size()) { continue; }
            if (all)
            {
                const std::size_t length = text.compare(code, 3, "// ") == 0 ? 3 : 2;
                (void)document_.replace({{line, code}, {line, code + length}}, {});
                if (line == at.line && at.byte > code) { moved = -static_cast<std::ptrdiff_t>(std::min(length, at.byte - code)); }
            }
            else
            {
                (void)document_.replace({{line, indent}, {line, indent}}, "// ");
                if (line == at.line && at.byte >= indent) { moved = 3; }
            }
        }
        document_.endGroup();
        if (selected) { select({{first, 0}, {last, document_.line(last).size()}}); }
        else { place({at.line, static_cast<std::size_t>(static_cast<std::ptrdiff_t>(at.byte) + moved)}); }
    }

    void CodeCursor::moveLines(bool down)
    {
        const auto [first, last] = selectedLines();
        if (down ? last + 1 >= document_.lineCount() : first == 0) { return; }
        const TextPosition caretWas = caret(), anchorWas = anchor();
        const std::size_t top = down ? first : first - 1, bottom = down ? last + 1 : last;
        std::string text;
        const auto add = [&](std::size_t from, std::size_t to) { for (std::size_t line = from; line <= to; ++line) { text += (text.empty() && line == from ? "" : "\n") + document_.line(line); } };
        if (down) { text = document_.line(bottom); for (std::size_t line = first; line <= last; ++line) { text += "\n" + document_.line(line); } }
        else { add(first, last); text += "\n" + document_.line(top); }
        (void)document_.replace({{top, 0}, {bottom, document_.line(bottom).size()}}, text);
        const auto shifted = [&](TextPosition at) { return document_.clamp({down ? at.line + 1 : at.line - 1, at.byte}); };
        select({shifted(anchorWas), shifted(caretWas)});
    }

    std::string CodeCursor::cut()
    {
        if (!hasSelection())
        {
            const std::size_t line = caret().line;
            selectLine(line);
            if (line + 1 >= document_.lineCount() && line > 0)
            {
                // The last line has no end of its own; the one before it gives up its.
                std::string text = document_.line(line) + "\n";
                settle(document_.replace({{line - 1, document_.line(line - 1).size()}, document_.end()}, {}));
                return text;
            }
        }
        std::string text = selectedText();
        replaceSelection({}, false);
        return text;
    }

    bool CodeCursor::undo()
    {
        const auto at = document_.undo();
        if (at) { settle(*at); }
        return at.has_value();
    }

    bool CodeCursor::redo()
    {
        const auto at = document_.redo();
        if (at) { settle(*at); }
        return at.has_value();
    }
}
