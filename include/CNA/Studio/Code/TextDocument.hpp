#pragma once

/**
 * @file TextDocument.hpp
 * @brief The text of one open file: lines, edits, undo, and the ways to count a position in it.
 *
 * The text is UTF-8. A position is a line and a *byte* in it, always between two characters. Other
 * countings are conversions: UTF-16 units, which language servers speak by default, and visual
 * columns, in which a tab reaches to the next stop.
 *
 * Every line keeps the ending it had, so a file with mixed endings that is opened and saved is the
 * same file. New lines get the ending most lines have.
 *
 * SPDX-License-Identifier: MS-PL
 */

#include <compare>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace CNA::Studio
{
    struct TextPosition
    {
        std::size_t line = 0;
        std::size_t byte = 0;
        friend auto operator<=>(const TextPosition&, const TextPosition&) = default;
    };

    struct TextRange
    {
        TextPosition start;
        TextPosition end;
        [[nodiscard]] bool isEmpty() const { return start == end; }
        friend bool operator==(const TextRange&, const TextRange&) = default;
    };

    /** @brief One edit, as it happened. Positions are of the text before it, except @ref newEnd. */
    struct TextChange
    {
        TextRange range;
        std::string_view text;
        TextPosition newEnd;
        /** @brief @ref range in UTF-16 units, which can no longer be computed afterwards. */
        TextRange utf16;
    };

    struct TextSearch
    {
        std::string text;
        bool matchCase = false;  ///< Otherwise A-Z and a-z are the same; other letters are not folded.
        bool wholeWord = false;
    };

    class TextDocument
    {
    public:
        TextDocument() : lines_(1) {}

        /** @brief Replaces everything and forgets the history. False, changing nothing, when @p bytes is not UTF-8. */
        bool load(std::string_view bytes);
        /** @brief The file, byte for byte, with its endings and its byte order mark if it had one. */
        [[nodiscard]] std::string bytes() const;

        [[nodiscard]] std::size_t lineCount() const { return lines_.size(); }
        /** @brief Without its ending. */
        [[nodiscard]] const std::string& line(std::size_t index) const { return lines_[index].text; }
        [[nodiscard]] TextPosition end() const { return {lines_.size() - 1, lines_.back().text.size()}; }
        [[nodiscard]] std::string text(const TextRange& range) const;

        /**
         * @brief Replaces @p range with @p text and returns the end of what was inserted.
         *
         * Any newline in @p text becomes the document's own. With @p typing, an edit that goes on
         * where the last one ended joins it, and undo takes both back.
         */
        TextPosition replace(TextRange range, std::string_view text, bool typing = false);
        /** @brief Everything until the matching @ref endGroup is one step of undo. Nests. */
        void beginGroup();
        void endGroup();
        /** @return Where the caret belongs, or nothing when there is nothing to undo. */
        std::optional<TextPosition> undo();
        std::optional<TextPosition> redo();
        [[nodiscard]] bool canUndo() const { return !undo_.empty(); }
        [[nodiscard]] bool canRedo() const { return !redo_.empty(); }

        /** @brief Counts up with every edit, undo and redo. */
        [[nodiscard]] std::int64_t revision() const { return revision_; }
        /** @brief False again when undo gets back to what was saved. */
        [[nodiscard]] bool isModified() const { return state_ != savedState_; }
        void markSaved();

        using Listener = std::function<void(const TextChange&)>;
        /** @brief Called after each edit, one at a time. Listeners must not edit. */
        void addListener(Listener listener) { listeners_.push_back(std::move(listener)); }

        /** @brief The nearest position that exists and is not inside a character. */
        [[nodiscard]] TextPosition clamp(TextPosition position) const;
        /** @brief One character on or back, across lines. */
        [[nodiscard]] TextPosition next(TextPosition position) const;
        [[nodiscard]] TextPosition previous(TextPosition position) const;
        /** @brief The word at @p position, or an empty range. */
        [[nodiscard]] TextRange wordAt(TextPosition position) const;

        [[nodiscard]] std::size_t utf16Column(TextPosition position) const;
        [[nodiscard]] TextPosition fromUtf16(std::size_t line, std::size_t column) const;
        [[nodiscard]] std::size_t visualColumn(TextPosition position, std::size_t tabWidth) const;
        /** @brief The position nearest to a visual column, for a click or a move between lines. */
        [[nodiscard]] TextPosition fromVisual(std::size_t line, std::size_t column, std::size_t tabWidth) const;

        /** @brief The next match at or after @p from, or before it when @p backward. Goes round at the end. */
        [[nodiscard]] std::optional<TextRange> find(const TextSearch& search, TextPosition from, bool backward = false) const;
        /** @brief All matches, which never overlap and never span lines. */
        [[nodiscard]] std::vector<TextRange> findAll(const TextSearch& search) const;

    private:
        enum class Ending : std::uint8_t { None, Lf, CrLf, Cr };
        struct Line
        {
            std::string text;
            Ending ending = Ending::None;
        };
        struct Edit
        {
            TextPosition start;
            std::string removed;   ///< Raw, with the endings that were there.
            std::string inserted;
        };
        struct Step
        {
            std::vector<Edit> edits;
            std::uint64_t before = 0;  ///< Which state of the text this leads from and to.
            std::uint64_t after = 0;
        };

        static std::vector<Line> split(std::string_view raw);
        static std::string_view endingText(Ending ending);
        [[nodiscard]] std::string raw(const TextRange& range) const;
        /** @brief Changes the lines and tells the listeners; knows nothing of undo. */
        TextPosition apply(const TextRange& range, std::string_view raw);
        [[nodiscard]] static TextPosition endOf(TextPosition start, std::string_view raw);
        void record(Edit edit, bool typing);

        std::vector<Line> lines_;
        Ending ending_ = Ending::Lf;
        bool byteOrderMark_ = false;
        std::vector<Step> undo_;
        std::vector<Step> redo_;
        int groupDepth_ = 0;
        bool groupOpen_ = false;   ///< The top of undo_ belongs to the open group.
        bool canJoin_ = false;     ///< The top of undo_ is typing that more typing may join.
        std::uint64_t state_ = 0;
        std::uint64_t savedState_ = 0;
        std::uint64_t lastState_ = 0;
        std::int64_t revision_ = 0;
        std::vector<Listener> listeners_;
    };

    [[nodiscard]] bool isUtf8(std::string_view bytes);
}
