// SPDX-License-Identifier: MS-PL
#pragma once

/**
 * @file CNA/Studio/Code/CodeCursor.hpp
 * @brief The caret and the selection in a TextDocument, and what keys do with them. No drawing.
 */

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

#include "CNA/Studio/Code/TextDocument.hpp"

namespace CNA::Studio
{
    enum class CodeMotion
    {
        Left, Right, WordLeft, WordRight, Up, Down, PageUp, PageDown, LineStart, LineEnd, DocumentStart, DocumentEnd
    };

    class CodeCursor
    {
    public:
        static constexpr std::size_t kTabWidth = 4;

        explicit CodeCursor(TextDocument& document) : document_(document) {}

        [[nodiscard]] TextPosition caret() const { return document_.clamp(caret_); }
        [[nodiscard]] TextPosition anchor() const { return document_.clamp(anchor_); }
        [[nodiscard]] TextRange selection() const;
        [[nodiscard]] bool hasSelection() const { return !selection().isEmpty(); }
        [[nodiscard]] std::string selectedText() const { return document_.text(selection()); }

        /** @param extend Leaves the other end of the selection where it is. */
        void place(TextPosition at, bool extend = false);
        void select(const TextRange& range);
        void selectAll() { select({{}, document_.end()}); }
        void selectWord(TextPosition at) { select(document_.wordAt(at)); }
        void selectLine(std::size_t line);
        /** @param page How many lines a page has. */
        void move(CodeMotion motion, bool extend = false, std::size_t page = 1);

        /** @brief What the keyboard gives: one character. A closing brace that begins its line moves one level out. */
        void type(std::string_view text);
        /** @brief Text from elsewhere, one step of undo. */
        void insert(std::string_view text);
        /** @brief Ends the line; the next one starts as deep as this one, or deeper after an opening brace. */
        void newLine();
        void backspace(bool word = false);
        void erase(bool word = false);
        /** @brief Selected lines move one level in; without a selection, spaces up to the next tab stop. */
        void indent();
        void unindent();
        void toggleComment();
        /** @brief Swaps the selected lines with the one above or below. */
        void moveLines(bool down);
        /** @brief Takes the selection out, or the whole line without one. */
        [[nodiscard]] std::string cut();
        bool undo();
        bool redo();

    private:
        [[nodiscard]] std::pair<std::size_t, std::size_t> selectedLines() const;
        [[nodiscard]] TextPosition wordEdge(TextPosition from, bool right) const;
        void replaceSelection(std::string_view text, bool typing);
        /** @brief The caret after an edit. */
        void settle(TextPosition at) { caret_ = anchor_ = at; column_.reset(); }

        TextDocument& document_;
        TextPosition caret_, anchor_;
        std::optional<std::size_t> column_;  ///< Where up and down want to be, in columns.
    };
}
