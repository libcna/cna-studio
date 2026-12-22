// SPDX-License-Identifier: MS-PL
#pragma once

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <CNAUI/scene/canvas/Canvas.hpp>
#include <CNAUI/scene/control/ListView.hpp>
#include <CNAUI/scene/control/ScrollBar.hpp>
#include <CNAUI/scene/input/InputEvents.hpp>
#include <CNAUI/scene/layout/Region.hpp>
#include <CNAUI/util/Subscription.hpp>

#include "CNA/Studio/Editor/CodeWorkspace.hpp"

namespace CNA::Studio::Editor
{
    /**
     * @brief Shows and edits one CodeFile.
     *
     * A canvas on which only the lines in view are drawn, so that the length of the file does not
     * matter. All that a key does to the text is in CodeCursor.
     */
    class CodeView final : public cnaui::scene::layout::Region
    {
    public:
        explicit CodeView(CodeWorkspace& code);

        void show(CodeFile* file);
        [[nodiscard]] CodeFile* file() const { return file_; }
        /** @brief Draws anew if anything has changed. Once per frame. */
        void update();
        /** @brief Scrolls until the caret is seen. @param middle To the middle, for a jump from elsewhere. */
        void reveal(bool middle = false);
        /** @brief Marks what matches; an empty text marks nothing. */
        void mark(const TextSearch& search);
        void suggest();

        [[nodiscard]] double lineHeight() const { return lineHeight_; }
        [[nodiscard]] std::size_t draws() const { return draws_; }
        /** @brief Milliseconds that the last drawing took, without what the window does with it. */
        [[nodiscard]] double drawTime() const { return drawTime_; }

        /** @brief What stands beside the pointer. */
        [[nodiscard]] const std::string& note() const { return note_; }
        [[nodiscard]] double gutter() const;
        [[nodiscard]] cnaui::geometry::Point2D placeOf(const TextPosition& at) const;

        /** @brief Dark writing on light ground, or the other way round. */
        void setLight(bool light) { light_ = light; }

        std::function<void()> onFind, onGoToLine, onSave;

    protected:
        void layoutChildren() override;

    private:
        struct Seen
        {
            const CodeFile* file = nullptr;
            std::int64_t text = 0;
            TextPosition caret, anchor;
            double x = 0, y = 0, width = 0, height = 0;
            std::uint64_t code = 0, breakpoints = 0;
            bool caretShown = false, focused = false, light = false;
            std::string composed, note;
            std::uint64_t marks = 0;
            friend bool operator==(const Seen&, const Seen&) = default;
        };

        void draw();
        void drawNote();
        void clampScroll();
        void keyPressed(cnaui::scene::input::KeyEvent& event);
        void keyTyped(cnaui::scene::input::KeyEvent& event);
        void mousePressed(cnaui::scene::input::MouseEvent& event);
        void hoverAt(double x, double y);
        void acceptSuggestion();
        void closeSuggestions();
        /** @brief After an edit or a move of the caret. */
        void touched();
        [[nodiscard]] double textWidth() const;
        [[nodiscard]] double textHeight() const;
        [[nodiscard]] TextPosition positionAt(double x, double y) const;
        [[nodiscard]] std::size_t pageLines() const;

        bool light_ = false;
        CodeWorkspace& code_;
        CodeFile* file_ = nullptr;
        std::shared_ptr<cnaui::scene::canvas::Canvas> canvas_;
        std::shared_ptr<cnaui::scene::control::ScrollBar> down_, across_;
        std::shared_ptr<cnaui::scene::control::ListView<std::string>> list_;
        std::vector<CodeCompletion> suggestions_;
        std::int64_t suggestedFor_ = -1;
        TextPosition suggestedAt_;
        cnaui::scene::text::Font font_;
        double charWidth_ = 8, lineHeight_ = 18;
        double widest_ = 0;
        TextSearch marked_;
        std::uint64_t marks_ = 0;
        std::string composed_;
        std::string note_;                ///< Beside the pointer: a problem, or what a name is.
        cnaui::geometry::Point2D noteAt_;
        std::optional<TextPosition> hovered_;
        std::chrono::steady_clock::time_point hoveredSince_, caretSince_;
        bool asked_ = false, selecting_ = false, syncing_ = false;
        Seen seen_;
        std::size_t draws_ = 0;
        double drawTime_ = 0;
        std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
        std::vector<cnaui::util::ScopedSubscription> subscriptions_;
    };
}
