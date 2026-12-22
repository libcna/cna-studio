// SPDX-License-Identifier: MS-PL
#include "CNA/Studio/Code/CppHighlighter.hpp"

#include <algorithm>
#include <array>
#include <cctype>

namespace CNA::Studio
{
    namespace
    {
        constexpr std::array kKeywords = std::to_array<std::string_view>({
            "alignas", "alignof", "and", "asm", "break", "case", "catch", "class", "co_await", "co_return", "co_yield", "concept",
            "const", "const_cast", "consteval", "constexpr", "constinit", "continue", "decltype", "default", "delete", "do",
            "dynamic_cast", "else", "enum", "explicit", "export", "extern", "false", "final", "for", "friend", "goto", "if", "import",
            "inline", "module", "mutable", "namespace", "new", "noexcept", "not", "nullptr", "operator", "or", "override", "private",
            "protected", "public", "reinterpret_cast", "requires", "return", "sizeof", "static", "static_assert", "static_cast",
            "struct", "switch", "template", "this", "thread_local", "throw", "true", "try", "typedef", "typeid", "typename", "union",
            "using", "virtual", "volatile", "while", "xor"});
        constexpr std::array kTypes = std::to_array<std::string_view>({
            "auto", "bool", "char", "char16_t", "char32_t", "char8_t", "double", "float", "int", "int16_t", "int32_t", "int64_t", "int8_t",
            "long", "ptrdiff_t", "short", "signed", "size_t", "string", "string_view", "uint16_t", "uint32_t", "uint64_t", "uint8_t",
            "unsigned", "void", "wchar_t"});
        static_assert(std::is_sorted(kKeywords.begin(), kKeywords.end()) && std::is_sorted(kTypes.begin(), kTypes.end()));

        bool starts(char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0 || c == '_' || static_cast<unsigned char>(c) >= 0x80U; }
        bool digit(char c) { return c >= '0' && c <= '9'; }
        bool goesOn(char c) { return starts(c) || digit(c); }
    }

    CppHighlighter::CppHighlighter(TextDocument& document) : document_(document)
    {
        reset();
        document.addListener([this](const TextChange& change) {
            // Lines after the edit keep the state they had, moved along; whether it still holds is
            // found out when somebody looks.
            const std::size_t first = change.range.start.line + 1;
            const std::size_t gone = change.range.end.line + 1;
            const std::size_t come = change.newEnd.line + 1;
            if (gone <= starts_.size())
            {
                starts_.erase(starts_.begin() + static_cast<std::ptrdiff_t>(first), starts_.begin() + static_cast<std::ptrdiff_t>(gone));
                starts_.insert(starts_.begin() + static_cast<std::ptrdiff_t>(first), come - first, State{});
            }
            const auto moved = [&](std::size_t line) { return line >= gone ? line - gone + come : std::min(line, first); };
            const bool alreadyDirty = valid_ < oldValid_;
            oldValid_ = alreadyDirty ? moved(oldValid_) : moved(valid_);
            dirtyEnd_ = std::max(alreadyDirty ? moved(dirtyEnd_) : come, come);
            valid_ = std::min(valid_, first);
            starts_.resize(document_.lineCount());
        });
    }

    void CppHighlighter::reset()
    {
        starts_.assign(document_.lineCount(), State{});
        valid_ = 1;
        dirtyEnd_ = oldValid_ = 0;
    }

    void CppHighlighter::advanceTo(std::size_t line)
    {
        while (valid_ <= line)
        {
            State state = read(document_.line(valid_ - 1), starts_[valid_ - 1], nullptr);
            ++linesRead_;
            if (valid_ >= dirtyEnd_ && valid_ < oldValid_ && starts_[valid_] == state)
            {
                valid_ = oldValid_;
                continue;
            }
            starts_[valid_++] = std::move(state);
        }
    }

    std::vector<CodeToken> CppHighlighter::tokens(std::size_t line)
    {
        std::vector<CodeToken> found;
        if (line >= document_.lineCount()) { return found; }
        if (starts_.size() != document_.lineCount()) { reset(); }
        advanceTo(line);
        (void)read(document_.line(line), starts_[line], &found);
        ++linesRead_;
        return found;
    }

    CppHighlighter::State CppHighlighter::read(std::string_view line, State state, std::vector<CodeToken>* tokens) const
    {
        const auto add = [&](std::size_t from, std::size_t to, CodeTokenKind kind) {
            if (tokens != nullptr && to > from) { tokens->push_back({from, to - from, kind}); }
        };
        const bool continued = !line.empty() && line.back() == '\\';
        bool directive = state.kind == State::Kind::Directive;
        std::size_t i = 0;

        if (state.kind == State::Kind::LineComment)
        {
            add(0, line.size(), CodeTokenKind::Comment);
            return continued ? state : State{};
        }
        while (true)
        {
            if (state.kind == State::Kind::BlockComment)
            {
                const std::size_t end = line.find("*/", i);
                add(i, end == std::string_view::npos ? line.size() : end + 2, CodeTokenKind::Comment);
                if (end == std::string_view::npos) { return state; }
                i = end + 2;
                state = {};
            }
            else if (state.kind == State::Kind::RawString)
            {
                const std::string closing = ")" + state.delimiter + "\"";
                const std::size_t end = line.find(closing, i);
                add(i, end == std::string_view::npos ? line.size() : end + closing.size(), CodeTokenKind::String);
                if (end == std::string_view::npos) { return state; }
                i = end + closing.size();
                state = {};
            }

            while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) { ++i; }
            if (i >= line.size()) { break; }
            const std::size_t from = i;
            const char c = line[i];

            if (c == '/' && i + 1 < line.size() && line[i + 1] == '/')
            {
                add(i, line.size(), CodeTokenKind::Comment);
                return continued ? State{State::Kind::LineComment, {}} : State{};
            }
            if (c == '/' && i + 1 < line.size() && line[i + 1] == '*')
            {
                const std::size_t end = line.find("*/", i + 2);
                add(from, end == std::string_view::npos ? line.size() : end + 2, CodeTokenKind::Comment);
                if (end == std::string_view::npos) { return {State::Kind::BlockComment, {}}; }
                i = end + 2;
                continue;
            }
            if (c == '#' && !directive && line.find_first_not_of(" \t") == i)
            {
                directive = true;
                ++i;
                while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) { ++i; }
                const std::size_t word = i;
                while (i < line.size() && goesOn(line[i])) { ++i; }
                add(from, i, CodeTokenKind::Preprocessor);
                if (line.substr(word, i - word) == "include")
                {
                    while (i < line.size() && line[i] == ' ') { ++i; }
                    const std::size_t end = i < line.size() && line[i] == '<' ? line.find('>', i) : std::string_view::npos;
                    if (end != std::string_view::npos) { add(i, end + 1, CodeTokenKind::String); i = end + 1; }
                }
                continue;
            }
            if (starts(c))
            {
                while (i < line.size() && goesOn(line[i])) { ++i; }
                const std::string_view word = line.substr(from, i - from);
                if (i < line.size() && line[i] == '"' && (word == "R" || word == "u8R" || word == "uR" || word == "UR" || word == "LR"))
                {
                    const std::size_t open = line.find('(', i);
                    if (open != std::string_view::npos && open - i <= 17)
                    {
                        const std::string delimiter{line.substr(i + 1, open - i - 1)};
                        const std::string closing = ")" + delimiter + "\"";
                        const std::size_t end = line.find(closing, open);
                        add(from, end == std::string_view::npos ? line.size() : end + closing.size(), CodeTokenKind::String);
                        if (end == std::string_view::npos) { return {State::Kind::RawString, delimiter}; }
                        i = end + closing.size();
                        continue;
                    }
                }
                if (std::binary_search(kKeywords.begin(), kKeywords.end(), word)) { add(from, i, CodeTokenKind::Keyword); }
                else if (std::binary_search(kTypes.begin(), kTypes.end(), word)) { add(from, i, CodeTokenKind::Type); }
                else if (i < line.size() && line[i] == '(') { add(from, i, CodeTokenKind::Function); }
                else if (word.front() >= 'A' && word.front() <= 'Z') { add(from, i, CodeTokenKind::Type); }
                continue;
            }
            if (digit(c) || (c == '.' && i + 1 < line.size() && digit(line[i + 1])))
            {
                while (i < line.size()
                       && (goesOn(line[i]) || line[i] == '.' || (line[i] == '\'' && i + 1 < line.size() && goesOn(line[i + 1]))
                           || ((line[i] == '+' || line[i] == '-') && std::string_view{"eEpP"}.contains(line[i - 1])
                               && !(line.substr(from).starts_with("0x") && (line[i - 1] == 'e' || line[i - 1] == 'E'))))) { ++i; }
                add(from, i, CodeTokenKind::Number);
                continue;
            }
            if (c == '"' || c == '\'')
            {
                ++i;
                while (i < line.size() && line[i] != c) { i += line[i] == '\\' ? 2 : 1; }
                i = std::min(i + 1, line.size());
                add(from, i, CodeTokenKind::String);
                continue;
            }
            ++i;
        }
        return directive && continued ? State{State::Kind::Directive, {}} : State{};
    }
}
