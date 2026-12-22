// SPDX-License-Identifier: MS-PL
#include "CodeView.hpp"

#include <algorithm>
#include <cmath>

#include <CNAUI/scene/control/ContextMenu.hpp>
#include <CNAUI/scene/input/Clipboard.hpp>
#include <CNAUI/scene/input/InputMethodRequests.hpp>
#include <CNAUI/scene/text/Text.hpp>

namespace CNA::Studio::Editor
{
    using namespace cnaui;
    using scene::input::KeyCode;
    using scene::input::KeyEvent;
    using scene::input::MouseButton;
    using scene::input::MouseEvent;
    using scene::paint::Color;
    using scene::text::Font;

    namespace
    {
        constexpr double kFontSize = 13, kBar = 12, kRow = 20;
        constexpr std::size_t kRows = 10;
        struct Palette
        {
            Color ground, gutter, number, thisNumber, thisLine, selected, unfocused, mark, text, error, warning, note, breakpoint, halted;
            Color keyword, type, function, literal, string, comment, directive;
        };
        const Palette& paletteOf(bool light)
        {
            static const Palette dark{
                Color::rgb(27, 30, 34), Color::rgb(31, 34, 39), Color::rgb(92, 101, 113), Color::rgb(180, 188, 200), Color::rgb(35, 39, 45), Color::rgb(52, 84, 120), Color::rgb(56, 63, 73),
                Color::rgb(92, 78, 36), Color::rgb(212, 216, 223), Color::rgb(240, 100, 95), Color::rgb(225, 175, 80), Color::rgb(45, 50, 58), Color::rgb(176, 52, 50), Color::rgb(84, 76, 28),
                Color::rgb(198, 134, 220), Color::rgb(95, 190, 200), Color::rgb(110, 170, 240), Color::rgb(215, 160, 105), Color::rgb(155, 195, 125), Color::rgb(115, 125, 138), Color::rgb(215, 130, 140)};
            static const Palette bright{
                Color::rgb(251, 251, 252), Color::rgb(240, 242, 245), Color::rgb(130, 138, 148), Color::rgb(50, 58, 68), Color::rgb(240, 244, 249), Color::rgb(176, 208, 240), Color::rgb(214, 219, 226),
                Color::rgb(255, 230, 150), Color::rgb(31, 36, 43), Color::rgb(190, 35, 30), Color::rgb(165, 105, 0), Color::rgb(232, 235, 239), Color::rgb(205, 65, 60), Color::rgb(255, 238, 160),
                Color::rgb(135, 45, 160), Color::rgb(0, 110, 125), Color::rgb(25, 90, 175), Color::rgb(160, 85, 10), Color::rgb(55, 115, 30), Color::rgb(105, 115, 128), Color::rgb(165, 45, 65)};
            return light ? bright : dark;
        }

        const Color& colourOf(CodeTokenKind kind, const Palette& look)
        {
            switch (kind)
            {
                case CodeTokenKind::Keyword: return look.keyword;
                case CodeTokenKind::Type: return look.type;
                case CodeTokenKind::Function: return look.function;
                case CodeTokenKind::Number: return look.literal;
                case CodeTokenKind::String: return look.string;
                case CodeTokenKind::Comment: return look.comment;
                case CodeTokenKind::Preprocessor: return look.directive;
            }
            return look.text;
        }

        /** @brief CNAUI brings no font of equal widths, so one of the system's is taken. */
        Font codeFont()
        {
            const std::vector<std::string> families = Font::getFamilies();
            for (const char* wanted : {"DejaVu Sans Mono", "JetBrains Mono", "Cascadia Mono", "Consolas", "Menlo", "Noto Sans Mono", "Liberation Mono", "Courier New"})
            {
                if (std::find(families.begin(), families.end(), wanted) != families.end()) { return Font::font(wanted, kFontSize); }
            }
            return Font::font(kFontSize);
        }

        double widthOf(const std::string& text, const Font& font)
        {
            scene::text::Text node(text);
            node.setFont(font);
            return node.getLayoutBounds().getWidth();
        }

        class CaretPlace final : public scene::input::InputMethodRequests
        {
        public:
            explicit CaretPlace(std::function<geometry::Point2D()> where) : where_(std::move(where)) {}
            geometry::Point2D getTextLocation(int) override { return where_(); }
            int getLocationOffset(int, int) override { return 0; }
            void cancelLatestCommittedText() override {}
            std::string getSelectedText() override { return {}; }

        private:
            std::function<geometry::Point2D()> where_;
        };

        bool startsWord(char c) { return c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
    }

    CodeView::CodeView(CodeWorkspace& code) : code_(code), font_(codeFont())
    {
        setId("code");
        setFocusTraversable(true);
        setCursor(scene::Cursor::TEXT);
        charWidth_ = widthOf(std::string(100, '0'), font_) / 100;
        lineHeight_ = std::ceil(kFontSize * 1.4);

        canvas_ = std::make_shared<scene::canvas::Canvas>();
        canvas_->setMouseTransparent(true);
        const auto bar = [this](geometry::Orientation orientation, const char* id) {
            auto made = std::make_shared<scene::control::ScrollBar>();
            made->setOrientation(orientation);
            made->setId(id);
            made->setCursor(scene::Cursor::DEFAULT);
            made->setFocusTraversable(false);
            subscriptions_.emplace_back(made->valueProperty().subscribe([this] {
                if (syncing_ || file_ == nullptr) { return; }
                file_->scrollX = across_->getValue();
                file_->scrollY = down_->getValue();
            }));
            return made;
        };
        down_ = bar(geometry::Orientation::VERTICAL, "code-down");
        across_ = bar(geometry::Orientation::HORIZONTAL, "code-across");
        list_ = std::make_shared<scene::control::ListView<std::string>>();
        list_->setId("completions");
        list_->setFixedCellSize(kRow);
        list_->setFocusTraversable(false);
        list_->setCursor(scene::Cursor::DEFAULT);
        list_->setVisible(false);
        list_->setOnMouseClicked([this](MouseEvent& event) { acceptSuggestion(); requestFocus(); event.consume(); });
        getChildren().addAll(canvas_, down_, across_, list_);

        setInputMethodRequests(std::make_shared<CaretPlace>([this] {
            return file_ != nullptr ? localToScreen(placeOf(file_->cursor.caret()).add(0, lineHeight_)) : localToScreen(geometry::Point2D{});
        }));
        setOnInputMethodTextChanged([this](scene::input::InputMethodEvent& event) {
            composed_.clear();
            for (const auto& run : event.getComposed()) { composed_ += run.getText(); }
            event.consume();
        });
        setOnKeyPressed([this](KeyEvent& event) { keyPressed(event); });
        setOnKeyTyped([this](KeyEvent& event) { keyTyped(event); });
        setOnMousePressed([this](MouseEvent& event) { mousePressed(event); });
        setOnMouseDragged([this](MouseEvent& event) {
            if (!selecting_ || file_ == nullptr) { return; }
            file_->cursor.place(positionAt(event.getX(), event.getY()), true);
            touched();
            event.consume();
        });
        setOnMouseReleased([this](MouseEvent&) { selecting_ = false; });
        setOnMouseMoved([this](MouseEvent& event) { hoverAt(event.getX(), event.getY()); });
        setOnMouseExited([this](MouseEvent&) { hovered_.reset(); note_.clear(); });
        setOnScroll([this](scene::input::ScrollEvent& event) {
            if (file_ == nullptr) { return; }
            const double lines = event.getDeltaY() / event.getMultiplierY() * 3 * lineHeight_;
            if (event.isShiftDown()) { file_->scrollX -= lines; } else { file_->scrollY -= lines; }
            file_->scrollX -= event.getDeltaX() / event.getMultiplierX() * 3 * lineHeight_;
            clampScroll();
            note_.clear();
            event.consume();
        });

        const auto item = [](const char* text, const char* id, std::function<void()> action) {
            auto made = std::make_shared<scene::control::MenuItem>(text);
            made->setId(id);
            made->setOnAction([action = std::move(action)](event::ActionEvent&) { action(); });
            return made;
        };
        const auto copy = [this] { if (file_ != nullptr && file_->cursor.hasSelection()) { scene::input::Clipboard::getSystemClipboard().setContent(scene::input::ClipboardContent().putString(file_->cursor.selectedText())); } };
        setOnContextMenuRequested([this, item, copy, menu = std::shared_ptr<scene::control::ContextMenu>{}](scene::input::ContextMenuEvent& event) mutable {
            if (file_ == nullptr) { return; }
            menu = std::make_shared<scene::control::ContextMenu>(
                item("Go to Definition", "go-to-definition", [this] { code_.goToDefinition(file_->cursor.caret()); }),
                item("Copy", "code-copy", copy),
                item("Paste", "code-paste", [this] {
                    if (!file_->readOnly) { file_->cursor.insert(scene::input::Clipboard::getSystemClipboard().getString()); touched(); }
                }));
            menu->show(*this, event.getScreenX(), event.getScreenY());
            event.consume();
        });
    }

    // --- places -----------------------------------------------------------------------------------

    double CodeView::gutter() const
    {
        std::size_t digits = 3;
        for (std::size_t lines = file_ != nullptr ? file_->text.lineCount() : 0; lines >= 1000; lines /= 10) { ++digits; }
        return (static_cast<double>(digits) + 2) * charWidth_;
    }
    double CodeView::textWidth() const { return std::max(0.0, getWidth() - kBar - gutter()); }
    double CodeView::textHeight() const { return std::max(0.0, getHeight() - kBar); }
    std::size_t CodeView::pageLines() const { return static_cast<std::size_t>(std::max(1.0, std::floor(textHeight() / lineHeight_) - 1)); }

    TextPosition CodeView::positionAt(double x, double y) const
    {
        const double line = std::floor((y + file_->scrollY) / lineHeight_);
        const double column = std::max(0.0, std::round((x - gutter() + file_->scrollX) / charWidth_));
        const auto last = static_cast<double>(file_->text.lineCount() - 1);
        return file_->text.fromVisual(static_cast<std::size_t>(std::clamp(line, 0.0, last)), static_cast<std::size_t>(column), CodeCursor::kTabWidth);
    }

    geometry::Point2D CodeView::placeOf(const TextPosition& at) const
    {
        return {gutter() + static_cast<double>(file_->text.visualColumn(at, CodeCursor::kTabWidth)) * charWidth_ - file_->scrollX,
                static_cast<double>(at.line) * lineHeight_ - file_->scrollY};
    }

    void CodeView::clampScroll()
    {
        if (file_ == nullptr) { return; }
        // The last line may be scrolled up to the top but one.
        const double high = std::max(0.0, static_cast<double>(file_->text.lineCount()) * lineHeight_ - std::min(textHeight(), 3 * lineHeight_));
        const double wide = std::max(0.0, widest_ - textWidth());
        file_->scrollY = std::clamp(file_->scrollY, 0.0, textHeight() > 0 ? high : file_->scrollY);
        file_->scrollX = std::clamp(file_->scrollX, 0.0, std::max(wide, file_->scrollX > wide ? 0.0 : wide));
        syncing_ = true;
        down_->setMax(high);
        down_->setVisibleAmount(textHeight());
        down_->setUnitIncrement(lineHeight_ * 3);
        down_->setBlockIncrement(textHeight());
        down_->setValue(file_->scrollY);
        across_->setMax(wide);
        across_->setVisibleAmount(textWidth());
        across_->setBlockIncrement(textWidth());
        across_->setValue(file_->scrollX);
        syncing_ = false;
    }

    void CodeView::reveal(bool middle)
    {
        if (file_ == nullptr) { return; }
        const TextPosition caret = file_->cursor.caret();
        const double x = placeOf(caret).getX() + file_->scrollX - gutter();
        const double y = static_cast<double>(caret.line) * lineHeight_;
        const double height = textHeight(), width = textWidth();
        if (y < file_->scrollY || y + lineHeight_ > file_->scrollY + height)
        {
            if (middle) { file_->scrollY = y - height / 2; }
            else { file_->scrollY = y < file_->scrollY ? y : y + lineHeight_ - height; }
        }
        widest_ = std::max(widest_, x + 4 * charWidth_);
        if (x < file_->scrollX) { file_->scrollX = std::max(0.0, x - 4 * charWidth_); }
        else if (x + 2 * charWidth_ > file_->scrollX + width) { file_->scrollX = x + 4 * charWidth_ - width; }
        clampScroll();
    }

    void CodeView::layoutChildren()
    {
        const double width = getWidth(), height = getHeight();
        canvas_->setWidth(width);
        canvas_->setHeight(height);
        canvas_->relocate(0, 0);
        down_->resizeRelocate(width - kBar, 0, kBar, std::max(0.0, height - kBar));
        across_->resizeRelocate(0, height - kBar, std::max(0.0, width - kBar), kBar);
        if (list_->isVisible() && file_ != nullptr)
        {
            const auto at = placeOf(suggestedAt_);
            const double tall = kRow * static_cast<double>(std::min(kRows, suggestions_.size())) + 4, wide = std::min(460.0, width - kBar);
            const double below = at.getY() + lineHeight_;
            list_->resizeRelocate(std::clamp(at.getX(), 0.0, std::max(0.0, width - kBar - wide)), below + tall <= height - kBar ? below : std::max(0.0, at.getY() - tall), wide, tall);
        }
    }

    // --- drawing ----------------------------------------------------------------------------------

    void CodeView::show(CodeFile* file)
    {
        if (file_ == file) { return; }
        file_ = file;
        widest_ = 0;
        composed_.clear();
        note_.clear();
        hovered_.reset();
        closeSuggestions();
        clampScroll();
    }

    void CodeView::mark(const TextSearch& search) { marked_ = search; ++marks_; }

    void CodeView::update()
    {
        const auto now = std::chrono::steady_clock::now();
        if (hovered_ && !asked_ && now - hoveredSince_ > std::chrono::milliseconds{500} && file_ != nullptr)
        {
            asked_ = true;
            code_.describe(*hovered_, [this, at = *hovered_, alive = std::weak_ptr<bool>{alive_}](const std::string& text) {
                if (!alive.expired() && hovered_ == at) { note_ = text; }
            });
        }
        Seen now_;
        now_.file = file_;
        now_.width = getWidth();
        now_.height = getHeight();
        now_.focused = isFocused();
        now_.light = light_;
        if (file_ != nullptr)
        {
            now_.text = file_->text.revision();
            now_.caret = file_->cursor.caret();
            now_.anchor = file_->cursor.anchor();
            now_.x = file_->scrollX;
            now_.y = file_->scrollY;
            now_.code = code_.revision();
            now_.breakpoints = code_.breakpointRevision();
            now_.composed = composed_;
            now_.note = note_;
            now_.marks = marks_;
            if (now_.caret != seen_.caret || now_.text != seen_.text) { caretSince_ = now; }
            now_.caretShown = now_.focused && std::chrono::duration_cast<std::chrono::milliseconds>(now - caretSince_).count() / 530 % 2 == 0;
            if (now_.text != seen_.text || now_.width != seen_.width || now_.height != seen_.height) { clampScroll(); now_.x = file_->scrollX; now_.y = file_->scrollY; }
        }
        if (now_ == seen_) { return; }
        seen_ = now_;
        draw();
        drawTime_ = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - now).count();
        ++draws_;
    }

    void CodeView::draw()
    {
        auto& g = canvas_->getGraphicsContext2D();
        const double width = getWidth(), height = getHeight();
        g.setFill(paletteOf(light_).ground);
        g.fillRect(0, 0, width, height);
        if (file_ == nullptr || width <= 0 || height <= 0) { return; }

        TextDocument& text = file_->text;
        const CodeCursor& cursor = file_->cursor;
        const TextRange selection = cursor.selection();
        const TextPosition caret = cursor.caret();
        const double left = gutter(), bottom = textHeight();
        const auto first = static_cast<std::size_t>(file_->scrollY / lineHeight_);
        const auto last = std::min(text.lineCount(), first + static_cast<std::size_t>(std::ceil(bottom / lineHeight_)) + 1);
        const auto columnOf = [&](std::size_t line, std::size_t byte) { return static_cast<double>(text.visualColumn({line, byte}, CodeCursor::kTabWidth)); };
        const double baseline = lineHeight_ * 0.74;
        const std::optional<std::size_t> halted = code_.haltedAt(*file_);

        g.setFont(font_);
        g.save();
        g.beginPath();
        g.rect(left, 0, std::max(0.0, width - left), bottom);
        g.clip();
        for (std::size_t line = first; line < last; ++line)
        {
            const std::string& bytes = text.line(line);
            const double y = static_cast<double>(line) * lineHeight_ - file_->scrollY;
            const auto x = [&](std::size_t byte) { return left + columnOf(line, byte) * charWidth_ - file_->scrollX; };
            const auto box = [&](std::size_t from, std::size_t to, const Color& colour, double extra = 0) {
                g.setFill(colour);
                g.fillRect(x(from), y, x(to) - x(from) + extra, lineHeight_);
            };
            if (line == halted) { g.setFill(paletteOf(light_).halted); g.fillRect(left, y, width - left, lineHeight_); }
            else if (line == caret.line && selection.isEmpty()) { g.setFill(paletteOf(light_).thisLine); g.fillRect(left, y, width - left, lineHeight_); }
            if (!marked_.text.empty())
            {
                TextPosition from{line, 0};
                while (const auto found = text.find(marked_, from))
                {
                    if (found->start.line != line || found->start < from || found->isEmpty()) { break; }
                    box(found->start.byte, found->end.line == line ? found->end.byte : bytes.size(), paletteOf(light_).mark);
                    if (found->end.line != line) { break; }
                    from = found->end;
                }
            }
            if (!selection.isEmpty() && line >= selection.start.line && line <= selection.end.line)
            {
                const std::size_t from = line == selection.start.line ? selection.start.byte : 0;
                const bool on = line < selection.end.line;
                box(from, on ? bytes.size() : selection.end.byte, isFocused() ? paletteOf(light_).selected : paletteOf(light_).unfocused, on ? charWidth_ / 2 : 0);
            }

            // Runs of one colour. What is not ASCII is placed one by one: another font may draw it, with other widths.
            const auto run = [&](std::size_t from, std::size_t to, const Color& colour) {
                g.setFill(colour);
                while (from < to)
                {
                    std::size_t end = from;
                    if (bytes[from] == ' ' || bytes[from] == '\t') { ++from; continue; }
                    if (static_cast<unsigned char>(bytes[from]) < 0x80) { while (end < to && static_cast<unsigned char>(bytes[end]) < 0x80 && bytes[end] != '\t') { ++end; } }
                    else { end = std::min(to, text.next({line, from}).line == line ? text.next({line, from}).byte : bytes.size()); }
                    const double at = x(from);
                    if (at > width) { return; }
                    if (at + static_cast<double>(end - from) * charWidth_ > left)
                    {
                        // Only the part in view of a line that is very long.
                        std::size_t skipped = 0;
                        if (at < left && end - from > 1) { skipped = std::min(end - from - 1, static_cast<std::size_t>((left - at) / charWidth_)); }
                        const auto most = static_cast<std::size_t>(width / charWidth_) + 2;
                        g.fillText(bytes.substr(from + skipped, std::min(end - from - skipped, most)), at + static_cast<double>(skipped) * charWidth_, y + baseline);
                    }
                    from = end;
                }
            };
            std::size_t done = 0;
            for (const CodeToken& token : file_->colours.tokens(line))
            {
                run(done, token.start, paletteOf(light_).text);
                run(token.start, token.start + token.length, colourOf(token.kind, paletteOf(light_)));
                done = token.start + token.length;
            }
            run(done, bytes.size(), paletteOf(light_).text);
            widest_ = std::max(widest_, (columnOf(line, bytes.size()) + 4) * charWidth_);
        }
        for (const CodeDiagnostic& problem : file_->problems)
        {
            if (problem.severity > 2) { continue; }
            const TextPosition from = text.clamp(problem.range.start), to = text.clamp(problem.range.end);
            if (from.line < first || from.line >= last) { continue; }
            const auto a = placeOf(from), b = to.line == from.line && to > from ? placeOf(to) : a.add(charWidth_, 0);
            g.setStroke(problem.severity == 1 ? paletteOf(light_).error : paletteOf(light_).warning);
            g.setLineWidth(1.2);
            std::vector<double> xs, ys;
            for (double at = a.getX(); at <= b.getX() + 0.1; at += 3) { xs.push_back(at); ys.push_back(a.getY() + lineHeight_ - (xs.size() % 2 == 0 ? 3.5 : 1.5)); }
            g.strokePolyline(xs, ys);
        }
        const auto at = placeOf(caret);
        if (!composed_.empty())
        {
            const double wide = widthOf(composed_, font_);
            g.setFill(paletteOf(light_).note);
            g.fillRect(at.getX(), at.getY(), wide, lineHeight_);
            g.setFill(paletteOf(light_).text);
            g.fillText(composed_, at.getX(), at.getY() + baseline);
            g.fillRect(at.getX(), at.getY() + lineHeight_ - 2, wide, 1);
        }
        else if (seen_.caretShown) { g.setFill(Color::WHITE); g.fillRect(at.getX() - 0.5, at.getY(), 1.5, lineHeight_); }
        g.restore();

        g.setFill(paletteOf(light_).gutter);
        g.fillRect(0, 0, left - charWidth_ / 2, height);
        g.setTextAlign(scene::text::TextAlignment::RIGHT);
        const Breakpoints::Lines& breakpoints = code_.breakpointsIn(*file_);
        for (std::size_t line = first; line < last; ++line)
        {
            const double y = static_cast<double>(line) * lineHeight_ - file_->scrollY;
            if (y > bottom) { break; }
            int worst = 0;
            for (const CodeDiagnostic& problem : file_->problems) { if (problem.range.start.line == line && problem.severity <= 2 && (worst == 0 || problem.severity < worst)) { worst = problem.severity; } }
            if (worst != 0) { g.setFill(worst == 1 ? paletteOf(light_).error : paletteOf(light_).warning); g.fillOval(3, y + lineHeight_ / 2 - 3, 6, 6); }
            // A breakpoint is the number on red; only framed where the running game has no code.
            if (breakpoints.contains(line))
            {
                const double wide = (static_cast<double>(std::to_string(line + 1).size()) + 0.9) * charWidth_, from = left - 0.85 * charWidth_ - wide;
                if (code_.isReachable(*file_, line)) { g.setFill(paletteOf(light_).breakpoint); g.fillRoundRect(from, y + 1, wide, lineHeight_ - 2, 5, 5); g.setFill(Color::WHITE); g.fillText(std::to_string(line + 1), left - 1.3 * charWidth_, y + baseline); continue; }
                g.setStroke(paletteOf(light_).breakpoint);
                g.setLineWidth(1);
                g.strokeRoundRect(from + 0.5, y + 1.5, wide - 1, lineHeight_ - 3, 5, 5);
            }
            g.setFill(line == caret.line ? paletteOf(light_).thisNumber : paletteOf(light_).number);
            g.fillText(std::to_string(line + 1), left - 1.3 * charWidth_, y + baseline);
        }
        g.setTextAlign(scene::text::TextAlignment::LEFT);
        g.setFill(paletteOf(light_).ground);
        g.fillRect(0, bottom, width, height - bottom);
        if (!note_.empty()) { drawNote(); }
    }

    void CodeView::drawNote()
    {
        auto& g = canvas_->getGraphicsContext2D();
        std::vector<std::string> lines;
        const auto most = static_cast<std::size_t>(std::max(20.0, std::min(90.0, getWidth() / charWidth_ - 6)));
        for (std::size_t at = 0; at < note_.size() && lines.size() < 14;)
        {
            std::size_t end = std::min(note_.find('\n', at), note_.size());
            std::string line = note_.substr(at, end - at);
            at = end + 1;
            while (line.size() > most && lines.size() < 14)
            {
                std::size_t cut = line.rfind(' ', most);
                if (cut == std::string::npos || cut == 0) { cut = most; while (cut > 1 && (static_cast<unsigned char>(line[cut]) & 0xC0) == 0x80) { --cut; } }
                lines.push_back(line.substr(0, cut));
                line.erase(0, cut + (cut < line.size() && line[cut] == ' ' ? 1 : 0));
            }
            if (!line.empty() || !lines.empty()) { lines.push_back(line); }
        }
        while (!lines.empty() && lines.back().empty()) { lines.pop_back(); }
        double wide = 0;
        for (const std::string& line : lines) { wide = std::max(wide, widthOf(line, font_)); }
        const double tall = static_cast<double>(lines.size()) * lineHeight_ + 10;
        wide += 16;
        const double x = std::clamp(noteAt_.getX(), 0.0, std::max(0.0, getWidth() - kBar - wide));
        const double y = noteAt_.getY() + lineHeight_ + tall < textHeight() ? noteAt_.getY() + lineHeight_ : std::max(0.0, noteAt_.getY() - tall - 4);
        g.setFill(paletteOf(light_).note);
        g.fillRoundRect(x, y, wide, tall, 6, 6);
        g.setStroke(paletteOf(light_).number);
        g.setLineWidth(1);
        g.strokeRoundRect(x + 0.5, y + 0.5, wide - 1, tall - 1, 6, 6);
        g.setFill(paletteOf(light_).text);
        for (std::size_t i = 0; i < lines.size(); ++i) { g.fillText(lines[i], x + 8, y + 5 + lineHeight_ * (static_cast<double>(i) + 0.74)); }
    }

    // --- hands ------------------------------------------------------------------------------------

    void CodeView::touched()
    {
        note_.clear();
        composed_.clear();
        reveal();
        if (list_->isVisible() && (file_->text.revision() != suggestedFor_)) { suggest(); }
    }

    void CodeView::hoverAt(double x, double y)
    {
        if (file_ == nullptr || x < gutter() || y > textHeight()) { hovered_.reset(); note_.clear(); return; }
        const TextPosition at = positionAt(x, y);
        if (hovered_ && file_->text.wordAt(*hovered_) == file_->text.wordAt(at) && hovered_->line == at.line) { return; }
        hovered_ = at;
        hoveredSince_ = std::chrono::steady_clock::now();
        asked_ = false;
        note_.clear();
        noteAt_ = {x, std::floor((y + file_->scrollY) / lineHeight_) * lineHeight_ - file_->scrollY};
        for (const CodeDiagnostic& problem : file_->problems)
        {
            if (problem.range.start <= at && at <= std::max(problem.range.end, file_->text.next(problem.range.start))) { note_ = problem.message; asked_ = true; }
        }
    }

    void CodeView::mousePressed(MouseEvent& event)
    {
        requestFocus();
        closeSuggestions();
        if (file_ == nullptr || (event.getButton() != MouseButton::PRIMARY && event.getButton() != MouseButton::SECONDARY)) { return; }
        CodeCursor& cursor = file_->cursor;
        const TextPosition at = positionAt(event.getX(), event.getY());
        if (event.getButton() == MouseButton::SECONDARY)
        {
            const TextRange chosen = cursor.selection();
            if (at < chosen.start || chosen.end < at) { cursor.place(at); }
        }
        else if (event.getX() < gutter() - charWidth_ / 2) { cursor.place({at.line, 0}); code_.toggleBreakpoint(); }
        else if (event.getClickCount() == 3) { cursor.selectLine(at.line); }
        else if (event.getClickCount() == 2) { cursor.selectWord(at); }
        else if (event.isControlDown()) { cursor.place(at); code_.goToDefinition(at); }
        else { cursor.place(at, event.isShiftDown()); selecting_ = true; }
        note_.clear();
        event.consume();
    }

    void CodeView::keyTyped(KeyEvent& event)
    {
        if (file_ == nullptr || (event.isControlDown() && !event.isAltDown()) || event.isMetaDown() || event.getCharacter().empty()) { return; }
        event.consume();
        const std::string& typed = event.getCharacter();
        if (file_->readOnly || static_cast<unsigned char>(typed[0]) < 0x20 || typed[0] == 0x7f) { return; }
        file_->cursor.type(typed);
        touched();
        const TextPosition caret = file_->cursor.caret();
        const std::string& line = file_->text.line(caret.line);
        const auto before = [&](std::size_t back) { return caret.byte >= back ? line[caret.byte - back] : '\0'; };
        const bool member = typed == "." || (typed == ">" && before(2) == '-') || (typed == ":" && before(2) == ':');
        if (member || (startsWord(typed[0]) && !list_->isVisible())) { suggest(); }
        else if (!startsWord(typed[0]) && !(typed[0] >= '0' && typed[0] <= '9')) { closeSuggestions(); }
    }

    void CodeView::keyPressed(KeyEvent& event)
    {
        if (file_ == nullptr) { return; }
        CodeCursor& cursor = file_->cursor;
        const KeyCode key = event.getCode();
        const bool shift = event.isShiftDown(), control = event.isControlDown(), alt = event.isAltDown();
        const bool writes = !file_->readOnly;
        auto& clipboard = scene::input::Clipboard::getSystemClipboard();
        const auto done = [&] { event.consume(); };
        const auto move = [&](CodeMotion motion) { closeSuggestions(); cursor.move(motion, shift, pageLines()); touched(); done(); };
        const auto edit = [&](auto action) { if (writes) { action(); touched(); } done(); };

        if (list_->isVisible() && !control && !alt)
        {
            auto& chosen = *list_->getSelectionModel();
            const int row = chosen.getSelectedIndex(), rows = static_cast<int>(suggestions_.size());
            const auto choose = [&](int to) { chosen.clearAndSelect(std::clamp(to, 0, rows - 1)); list_->scrollTo(std::max(0, to - static_cast<int>(kRows) / 2)); done(); };
            if (key == KeyCode::DOWN) { choose(row + 1 >= rows ? 0 : row + 1); return; }
            if (key == KeyCode::UP) { choose(row <= 0 ? rows - 1 : row - 1); return; }
            if (key == KeyCode::PAGE_DOWN) { choose(row + static_cast<int>(kRows)); return; }
            if (key == KeyCode::PAGE_UP) { choose(row - static_cast<int>(kRows)); return; }
            if (key == KeyCode::ENTER || key == KeyCode::TAB) { acceptSuggestion(); done(); return; }
            if (key == KeyCode::ESCAPE) { closeSuggestions(); done(); return; }
        }

        if (key == KeyCode::LEFT && alt) { code_.goBack(); done(); }
        else if (key == KeyCode::LEFT) { move(control ? CodeMotion::WordLeft : CodeMotion::Left); }
        else if (key == KeyCode::RIGHT) { move(control ? CodeMotion::WordRight : CodeMotion::Right); }
        else if (key == KeyCode::UP && alt) { edit([&] { cursor.moveLines(false); }); }
        else if (key == KeyCode::DOWN && alt) { edit([&] { cursor.moveLines(true); }); }
        else if (key == KeyCode::UP && control) { file_->scrollY -= lineHeight_; clampScroll(); done(); }
        else if (key == KeyCode::DOWN && control) { file_->scrollY += lineHeight_; clampScroll(); done(); }
        else if (key == KeyCode::UP) { move(CodeMotion::Up); }
        else if (key == KeyCode::DOWN) { move(CodeMotion::Down); }
        else if (key == KeyCode::PAGE_UP) { move(CodeMotion::PageUp); }
        else if (key == KeyCode::PAGE_DOWN) { move(CodeMotion::PageDown); }
        else if (key == KeyCode::HOME) { move(control ? CodeMotion::DocumentStart : CodeMotion::LineStart); }
        else if (key == KeyCode::END) { move(control ? CodeMotion::DocumentEnd : CodeMotion::LineEnd); }
        else if (key == KeyCode::ENTER && !alt) { closeSuggestions(); edit([&] { cursor.newLine(); }); }
        else if (key == KeyCode::TAB && !control && !alt) { edit([&] { if (shift) { cursor.unindent(); } else { cursor.indent(); } }); }
        else if (key == KeyCode::BACK_SPACE) { edit([&] { cursor.backspace(control); }); }
        else if (key == KeyCode::DELETE && !shift) { edit([&] { cursor.erase(control); }); }
        else if (key == KeyCode::ESCAPE) { note_.clear(); cursor.place(cursor.caret()); done(); }
        else if (key == KeyCode::F9) { code_.toggleBreakpoint(); done(); }
        else if (key == KeyCode::F12) { code_.goToDefinition(cursor.caret()); done(); }
        else if (control && !alt)
        {
            if (key == KeyCode::A) { cursor.selectAll(); done(); }
            else if (key == KeyCode::C) { if (cursor.hasSelection()) { clipboard.setContent(scene::input::ClipboardContent().putString(cursor.selectedText())); } done(); }
            else if (key == KeyCode::X) { edit([&] { clipboard.setContent(scene::input::ClipboardContent().putString(cursor.cut())); }); }
            else if (key == KeyCode::V) { edit([&] { if (clipboard.hasString()) { cursor.insert(clipboard.getString()); } }); }
            else if (key == KeyCode::Z && !shift) { edit([&] { (void)cursor.undo(); }); }
            else if (key == KeyCode::Z || key == KeyCode::Y) { edit([&] { (void)cursor.redo(); }); }
            else if (key == KeyCode::SLASH) { edit([&] { cursor.toggleComment(); }); }
            else if (key == KeyCode::SPACE) { suggest(); done(); }
            else if (key == KeyCode::F && !shift) { if (onFind) { onFind(); } done(); }
            else if (key == KeyCode::G) { if (onGoToLine) { onGoToLine(); } done(); }
            else if (key == KeyCode::S && !shift) { if (onSave) { onSave(); } done(); }
        }
        // Its character comes as another event; shortcuts of the window are not for text.
        else if (!alt && key == KeyCode::SPACE) { done(); }
    }

    // --- suggestions ------------------------------------------------------------------------------

    void CodeView::suggest()
    {
        if (file_ == nullptr || file_->readOnly) { return; }
        const TextPosition at = file_->cursor.caret();
        const std::int64_t revision = file_->text.revision();
        suggestedFor_ = revision;
        code_.complete([this, file = file_, at, revision, alive = std::weak_ptr<bool>{alive_}](std::vector<CodeCompletion> found) {
            if (alive.expired() || file != file_ || revision != file_->text.revision() || at != file_->cursor.caret()) { return; }
            if (found.empty() || !isFocused()) { closeSuggestions(); return; }
            if (found.size() > 200) { found.resize(200); }
            suggestions_ = std::move(found);
            suggestedAt_ = std::min(suggestions_.front().replaces.start, at);
            std::vector<std::string> rows;
            for (const CodeCompletion& one : suggestions_) { rows.push_back(one.detail.empty() ? one.label : one.label + "    " + one.detail); }
            list_->getItems().setAll(std::move(rows));
            list_->setVisible(true);
            list_->getSelectionModel()->clearAndSelect(0);
            list_->scrollTo(0);
            requestLayout();
        });
    }

    void CodeView::acceptSuggestion()
    {
        const int row = list_->getSelectionModel()->getSelectedIndex();
        if (file_ == nullptr || row < 0 || static_cast<std::size_t>(row) >= suggestions_.size()) { closeSuggestions(); return; }
        const CodeCompletion one = suggestions_[static_cast<std::size_t>(row)];
        closeSuggestions();
        file_->cursor.select({one.replaces.start, std::max(one.replaces.end, file_->cursor.caret())});
        file_->cursor.insert(one.insertText.empty() ? one.label : one.insertText);
        touched();
    }

    void CodeView::closeSuggestions()
    {
        suggestions_.clear();
        suggestedFor_ = -1;
        list_->setVisible(false);
    }
}
