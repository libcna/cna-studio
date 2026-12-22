// SPDX-License-Identifier: MS-PL
#include "CNA/Studio/Code/TextDocument.hpp"

#include <algorithm>
#include <array>
#include <iterator>

namespace CNA::Studio
{
    namespace
    {
        bool continues(char c) { return (static_cast<unsigned char>(c) & 0xC0U) == 0x80U; }
        /** @brief The bytes of the character starting with @p first, in text known to be UTF-8. */
        std::size_t lengthOf(char first)
        {
            const auto c = static_cast<unsigned char>(first);
            return c < 0x80U ? 1 : c < 0xE0U ? 2 : c < 0xF0U ? 3 : 4;
        }
        bool isWord(char c)
        {
            const auto u = static_cast<unsigned char>(c);
            return u >= 0x80U || (u >= '0' && u <= '9') || (u >= 'A' && u <= 'Z') || (u >= 'a' && u <= 'z') || u == '_';
        }
        char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; }

        std::size_t findIn(const std::string& line, const TextSearch& search, std::size_t from)
        {
            const auto same = [&](char a, char b) { return search.matchCase ? a == b : lower(a) == lower(b); };
            for (auto at = line.begin() + static_cast<std::ptrdiff_t>(std::min(from, line.size()));; ++at)
            {
                at = std::search(at, line.end(), search.text.begin(), search.text.end(), same);
                if (at == line.end()) { return std::string::npos; }
                const auto end = at + static_cast<std::ptrdiff_t>(search.text.size());
                const bool alone = (at == line.begin() || !isWord(*std::prev(at)) || !isWord(*at))
                                && (end == line.end() || !isWord(*end) || !isWord(*std::prev(end)));
                if (!search.wholeWord || alone) { return static_cast<std::size_t>(at - line.begin()); }
            }
        }
    }

    bool isUtf8(std::string_view bytes)
    {
        for (std::size_t i = 0; i < bytes.size();)
        {
            const auto first = static_cast<unsigned char>(bytes[i]);
            const std::size_t length = first < 0x80U ? 1 : first >= 0xC2U && first < 0xE0U ? 2 : first >= 0xE0U && first < 0xF0U ? 3
                                     : first >= 0xF0U && first < 0xF5U ? 4 : 0;
            if (length == 0 || i + length > bytes.size()) { return false; }
            for (std::size_t k = 1; k < length; ++k) { if (!continues(bytes[i + k])) { return false; } }
            const auto second = length > 1 ? static_cast<unsigned char>(bytes[i + 1]) : 0U;
            // Overlong forms, surrogates, and beyond the last code point.
            if ((first == 0xE0U && second < 0xA0U) || (first == 0xEDU && second > 0x9FU) || (first == 0xF0U && second < 0x90U)
                || (first == 0xF4U && second > 0x8FU)) { return false; }
            i += length;
        }
        return true;
    }

    std::string_view TextDocument::endingText(Ending ending)
    {
        switch (ending)
        {
            case Ending::Lf: return "\n";
            case Ending::CrLf: return "\r\n";
            case Ending::Cr: return "\r";
            case Ending::None: break;
        }
        return {};
    }

    std::vector<TextDocument::Line> TextDocument::split(std::string_view raw)
    {
        std::vector<Line> lines;
        std::size_t start = 0;
        for (std::size_t at = raw.find_first_of("\r\n"); at != std::string_view::npos; at = raw.find_first_of("\r\n", start))
        {
            const Ending ending = raw[at] == '\n' ? Ending::Lf : at + 1 < raw.size() && raw[at + 1] == '\n' ? Ending::CrLf : Ending::Cr;
            lines.push_back({std::string{raw.substr(start, at - start)}, ending});
            start = at + (ending == Ending::CrLf ? 2 : 1);
        }
        lines.push_back({std::string{raw.substr(start)}, Ending::None});
        return lines;
    }

    bool TextDocument::load(std::string_view bytes)
    {
        if (!isUtf8(bytes)) { return false; }
        constexpr std::string_view kMark = "\xEF\xBB\xBF";
        byteOrderMark_ = bytes.starts_with(kMark);
        lines_ = split(byteOrderMark_ ? bytes.substr(kMark.size()) : bytes);
        std::array<std::size_t, 4> counts{};
        for (const Line& line : lines_) { ++counts[static_cast<std::size_t>(line.ending)]; }
        ending_ = Ending::Lf;
        for (const Ending other : {Ending::CrLf, Ending::Cr})
        {
            if (counts[static_cast<std::size_t>(other)] > counts[static_cast<std::size_t>(ending_)]) { ending_ = other; }
        }
        undo_.clear();
        redo_.clear();
        groupDepth_ = 0;
        groupOpen_ = canJoin_ = false;
        state_ = savedState_ = ++lastState_;
        ++revision_;
        return true;
    }

    std::string TextDocument::bytes() const
    {
        std::string all = byteOrderMark_ ? "\xEF\xBB\xBF" : "";
        std::size_t size = all.size();
        for (const Line& line : lines_) { size += line.text.size() + 2; }
        all.reserve(size);
        for (const Line& line : lines_) { all.append(line.text).append(endingText(line.ending)); }
        return all;
    }

    std::string TextDocument::raw(const TextRange& range) const
    {
        const auto& [start, end] = range;
        if (start.line == end.line) { return lines_[start.line].text.substr(start.byte, end.byte - start.byte); }
        std::string text = lines_[start.line].text.substr(start.byte);
        text += endingText(lines_[start.line].ending);
        for (std::size_t i = start.line + 1; i < end.line; ++i) { text.append(lines_[i].text).append(endingText(lines_[i].ending)); }
        return text.append(lines_[end.line].text, 0, end.byte);
    }

    std::string TextDocument::text(const TextRange& range) const
    {
        TextRange inside{clamp(range.start), clamp(range.end)};
        if (inside.end < inside.start) { std::swap(inside.start, inside.end); }
        return raw(inside);
    }

    TextPosition TextDocument::endOf(TextPosition start, std::string_view raw)
    {
        const std::vector<Line> lines = split(raw);
        return lines.size() == 1 ? TextPosition{start.line, start.byte + raw.size()}
                                 : TextPosition{start.line + lines.size() - 1, lines.back().text.size()};
    }

    TextPosition TextDocument::apply(const TextRange& range, std::string_view raw)
    {
        TextChange change{range, raw, {}, {{range.start.line, utf16Column(range.start)}, {range.end.line, utf16Column(range.end)}}};
        const auto [start, end] = range;
        if (start.line == end.line && raw.find_first_of("\r\n") == std::string_view::npos)
        {
            lines_[start.line].text.replace(start.byte, end.byte - start.byte, raw);
            change.newEnd = {start.line, start.byte + raw.size()};
        }
        else
        {
            std::vector<Line> fresh = split(raw);
            change.newEnd = {start.line + fresh.size() - 1, fresh.back().text.size() + (fresh.size() == 1 ? start.byte : 0)};
            const Line& last = lines_[end.line];
            fresh.back().text.append(last.text, end.byte);
            fresh.back().ending = last.ending;
            fresh.front().text.insert(0, lines_[start.line].text, 0, start.byte);
            // Overwrite what both have, then move the rest once.
            const auto first = lines_.begin() + static_cast<std::ptrdiff_t>(start.line);
            const std::size_t old = end.line - start.line + 1;
            const std::size_t shared = std::min(old, fresh.size());
            const auto middle = fresh.begin() + static_cast<std::ptrdiff_t>(shared);
            const auto written = std::move(fresh.begin(), middle, first);
            if (old > shared) { lines_.erase(written, first + static_cast<std::ptrdiff_t>(old)); }
            else { lines_.insert(written, std::make_move_iterator(middle), std::make_move_iterator(fresh.end())); }
        }
        ++revision_;
        for (const Listener& listener : listeners_) { listener(change); }
        return change.newEnd;
    }

    void TextDocument::record(Edit edit, bool typing)
    {
        redo_.clear();
        const std::uint64_t before = state_;
        state_ = ++lastState_;
        if (groupOpen_)
        {
            undo_.back().edits.push_back(std::move(edit));
            undo_.back().after = state_;
            return;
        }
        const bool plain = typing && edit.inserted.find_first_of("\r\n") == std::string::npos && edit.removed.find_first_of("\r\n") == std::string::npos;
        // What was saved has to stay a state that undo can reach.
        if (canJoin_ && plain && groupDepth_ == 0 && before != savedState_)
        {
            Edit& last = undo_.back().edits.back();
            const bool goesOn = edit.removed.empty() && edit.start == endOf(last.start, last.inserted);
            const bool erasesOn = edit.inserted.empty() && last.inserted.empty() && edit.start.line == last.start.line
                               && edit.start.byte + edit.removed.size() == last.start.byte;
            if (goesOn && !last.inserted.empty()) { last.inserted += edit.inserted; undo_.back().after = state_; return; }
            if (erasesOn)
            {
                last.start = edit.start;
                last.removed.insert(0, edit.removed);
                undo_.back().after = state_;
                return;
            }
        }
        undo_.push_back({{std::move(edit)}, before, state_});
        groupOpen_ = groupDepth_ > 0;
        canJoin_ = plain && groupDepth_ == 0;
    }

    TextPosition TextDocument::replace(TextRange range, std::string_view text, bool typing)
    {
        range = {clamp(range.start), clamp(range.end)};
        if (range.end < range.start) { std::swap(range.start, range.end); }
        std::string own;
        own.reserve(text.size());
        const std::vector<Line> lines = split(text);
        for (std::size_t i = 0; i < lines.size(); ++i)
        {
            if (i > 0) { own += endingText(ending_); }
            own += lines[i].text;
        }
        std::string removed = raw(range);
        if (removed == own || !isUtf8(own)) { return range.end; }
        const TextPosition end = apply(range, own);
        record({range.start, std::move(removed), std::move(own)}, typing);
        return end;
    }

    void TextDocument::beginGroup() { ++groupDepth_; }
    void TextDocument::endGroup()
    {
        if (groupDepth_ > 0 && --groupDepth_ == 0) { groupOpen_ = canJoin_ = false; }
    }

    std::optional<TextPosition> TextDocument::undo()
    {
        if (undo_.empty()) { return std::nullopt; }
        Step step = std::move(undo_.back());
        undo_.pop_back();
        TextPosition caret;
        for (auto edit = step.edits.rbegin(); edit != step.edits.rend(); ++edit)
        {
            caret = apply({edit->start, endOf(edit->start, edit->inserted)}, edit->removed);
        }
        state_ = step.before;
        redo_.push_back(std::move(step));
        groupOpen_ = canJoin_ = false;
        return caret;
    }

    std::optional<TextPosition> TextDocument::redo()
    {
        if (redo_.empty()) { return std::nullopt; }
        Step step = std::move(redo_.back());
        redo_.pop_back();
        TextPosition caret;
        for (const Edit& edit : step.edits) { caret = apply({edit.start, endOf(edit.start, edit.removed)}, edit.inserted); }
        state_ = step.after;
        undo_.push_back(std::move(step));
        groupOpen_ = canJoin_ = false;
        return caret;
    }

    void TextDocument::markSaved() { savedState_ = state_; canJoin_ = false; }

    TextPosition TextDocument::clamp(TextPosition position) const
    {
        if (position.line >= lines_.size()) { return end(); }
        const std::string& text = lines_[position.line].text;
        position.byte = std::min(position.byte, text.size());
        while (position.byte < text.size() && position.byte > 0 && continues(text[position.byte])) { --position.byte; }
        return position;
    }

    TextPosition TextDocument::next(TextPosition position) const
    {
        position = clamp(position);
        const std::string& text = lines_[position.line].text;
        if (position.byte < text.size()) { return {position.line, position.byte + lengthOf(text[position.byte])}; }
        return position.line + 1 < lines_.size() ? TextPosition{position.line + 1, 0} : position;
    }

    TextPosition TextDocument::previous(TextPosition position) const
    {
        position = clamp(position);
        if (position.byte > 0) { return clamp({position.line, position.byte - 1}); }
        return position.line > 0 ? TextPosition{position.line - 1, lines_[position.line - 1].text.size()} : position;
    }

    TextRange TextDocument::wordAt(TextPosition position) const
    {
        position = clamp(position);
        const std::string& text = lines_[position.line].text;
        std::size_t first = position.byte;
        std::size_t last = position.byte;
        while (first > 0 && isWord(text[first - 1])) { --first; }
        while (last < text.size() && isWord(text[last])) { ++last; }
        return {{position.line, first}, {position.line, last}};
    }

    std::size_t TextDocument::utf16Column(TextPosition position) const
    {
        const std::string& text = lines_[position.line].text;
        std::size_t units = 0;
        for (std::size_t i = 0; i < std::min(position.byte, text.size()); i += lengthOf(text[i])) { units += lengthOf(text[i]) == 4 ? 2 : 1; }
        return units;
    }

    TextPosition TextDocument::fromUtf16(std::size_t line, std::size_t column) const
    {
        if (line >= lines_.size()) { return end(); }
        const std::string& text = lines_[line].text;
        std::size_t i = 0;
        for (std::size_t units = 0; i < text.size() && units < column; i += lengthOf(text[i])) { units += lengthOf(text[i]) == 4 ? 2 : 1; }
        return {line, i};
    }

    std::size_t TextDocument::visualColumn(TextPosition position, std::size_t tabWidth) const
    {
        const std::string& text = lines_[position.line].text;
        const std::size_t tab = std::max<std::size_t>(tabWidth, 1);
        std::size_t column = 0;
        for (std::size_t i = 0; i < std::min(position.byte, text.size()); i += lengthOf(text[i])) { column += text[i] == '\t' ? tab - column % tab : 1; }
        return column;
    }

    TextPosition TextDocument::fromVisual(std::size_t line, std::size_t column, std::size_t tabWidth) const
    {
        if (line >= lines_.size()) { return end(); }
        const std::string& text = lines_[line].text;
        const std::size_t tab = std::max<std::size_t>(tabWidth, 1);
        std::size_t at = 0;
        std::size_t i = 0;
        while (i < text.size())
        {
            const std::size_t width = text[i] == '\t' ? tab - at % tab : 1;
            if (at + width > column) { return {line, (column - at) * 2 > width ? i + lengthOf(text[i]) : i}; }
            at += width;
            i += lengthOf(text[i]);
        }
        return {line, i};
    }

    std::vector<TextRange> TextDocument::findAll(const TextSearch& search) const
    {
        std::vector<TextRange> found;
        if (search.text.empty()) { return found; }
        for (std::size_t line = 0; line < lines_.size(); ++line)
        {
            for (std::size_t at = findIn(lines_[line].text, search, 0); at != std::string::npos;
                 at = findIn(lines_[line].text, search, at + search.text.size()))
            {
                found.push_back({{line, at}, {line, at + search.text.size()}});
            }
        }
        return found;
    }

    std::optional<TextRange> TextDocument::find(const TextSearch& search, TextPosition from, bool backward) const
    {
        if (search.text.empty()) { return std::nullopt; }
        from = clamp(from);
        for (std::size_t step = 0; step <= lines_.size(); ++step)
        {
            const std::size_t line = backward ? (from.line + lines_.size() - step % lines_.size()) % lines_.size() : (from.line + step) % lines_.size();
            const std::string& text = lines_[line].text;
            std::optional<std::size_t> best;
            for (std::size_t at = findIn(text, search, step == 0 && !backward ? from.byte : 0); at != std::string::npos; at = findIn(text, search, at + 1))
            {
                if (backward && step == 0 && at + search.text.size() > from.byte) { break; }
                best = at;
                if (!backward) { break; }
            }
            if (best) { return TextRange{{line, *best}, {line, *best + search.text.size()}}; }
        }
        return std::nullopt;
    }
}
