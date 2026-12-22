#pragma once

/**
 * @file CppHighlighter.hpp
 * @brief Colours C++ a line at a time, so that only visible lines cost anything.
 *
 * A line's colours depend on the text before it through one small state: inside a block comment, a raw
 * string, or a continued line. The states are kept, and after an edit only the lines whose state
 * really changed are read again.
 *
 * SPDX-License-Identifier: MS-PL
 */

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "CNA/Studio/Code/TextDocument.hpp"

namespace CNA::Studio
{
    enum class CodeTokenKind : std::uint8_t { Keyword, Type, Function, Number, String, Comment, Preprocessor };

    struct CodeToken
    {
        std::size_t start = 0;   ///< In bytes.
        std::size_t length = 0;
        CodeTokenKind kind = CodeTokenKind::Keyword;
        friend bool operator==(const CodeToken&, const CodeToken&) = default;
    };

    class CppHighlighter
    {
    public:
        /** @brief Follows @p document, which must outlive this. */
        explicit CppHighlighter(TextDocument& document);
        CppHighlighter(const CppHighlighter&) = delete;
        CppHighlighter& operator=(const CppHighlighter&) = delete;

        /** @brief The coloured parts of a line, in order. What is between them has no colour of its own. */
        [[nodiscard]] std::vector<CodeToken> tokens(std::size_t line);
        /** @brief How many lines were read so far. For tests: it is the whole cost. */
        [[nodiscard]] std::size_t linesRead() const { return linesRead_; }
        /** @brief Forget everything, after the document was loaded anew. */
        void reset();

    private:
        struct State
        {
            enum class Kind : std::uint8_t { Code, BlockComment, RawString, LineComment, Directive } kind = Kind::Code;
            std::string delimiter;  ///< Of a raw string.
            friend bool operator==(const State&, const State&) = default;
        };
        State read(std::string_view line, State state, std::vector<CodeToken>* tokens) const;
        void advanceTo(std::size_t line);

        const TextDocument& document_;
        std::vector<State> starts_;    ///< The state each line starts in.
        std::size_t valid_ = 1;        ///< Lines before this one have a right start.
        std::size_t dirtyEnd_ = 0;     ///< From here on starts_ is right if it agrees at one line.
        std::size_t oldValid_ = 0;     ///< How far it was right before the edits.
        std::size_t linesRead_ = 0;
    };
}
