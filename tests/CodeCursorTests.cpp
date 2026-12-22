// SPDX-License-Identifier: MS-PL
#include "TestHarness.hpp"

#include "CNA/Studio/Code/CodeCursor.hpp"

using namespace CNA::Studio;

namespace
{
    /** @brief A text written with the caret as `|` and the other end of a selection as `^`. */
    struct Page
    {
        explicit Page(std::string marked)
        {
            const auto take = [&](char mark) {
                const std::size_t at = marked.find(mark);
                if (at != std::string::npos) { marked.erase(at, 1); }
                return at;
            };
            std::size_t caret = marked.find('|'), anchor = marked.find('^');
            const bool selected = anchor != std::string::npos;
            if (selected && anchor > caret) { anchor = take('^') - 1; caret = take('|'); }
            else { caret = take('|'); if (selected) { anchor = take('^'); --caret; } }
            CNA_STUDIO_EXPECT(text.load(marked));
            const auto place = [&](std::size_t offset) {
                TextPosition at;
                for (std::size_t i = 0; i < offset; ++i) { if (marked[i] == '\n') { ++at.line; at.byte = 0; } else { ++at.byte; } }
                return at;
            };
            cursor.select({place(selected ? anchor : caret), place(caret)});
        }
        std::string shown() const
        {
            std::string all = text.bytes();
            const auto offset = [&](TextPosition at) {
                std::size_t sum = at.byte;
                for (std::size_t line = 0; line < at.line; ++line) { sum += text.line(line).size() + 1; }
                return sum;
            };
            const std::size_t caret = offset(cursor.caret()), anchor = offset(cursor.anchor());
            if (caret == anchor) { return all.insert(caret, "|"); }
            all.insert(std::max(caret, anchor), caret > anchor ? "|" : "^");
            return all.insert(std::min(caret, anchor), caret > anchor ? "^" : "|");
        }
        TextDocument text;
        CodeCursor cursor{text};
    };

    template <typename Action>
    std::string after(const std::string& before, Action action)
    {
        Page page{before};
        action(page.cursor);
        return page.shown();
    }
}

CNA_STUDIO_TEST(TheCaretMovesByCharactersWordsAndLines)
{
    using M = CodeMotion;
    const auto moved = [](const std::string& text, M motion, bool extend = false) { return after(text, [&](CodeCursor& c) { c.move(motion, extend, 2); }); };
    CNA_STUDIO_EXPECT_EQ(moved("a\u010d|b", M::Left), std::string{"a|\u010db"});
    CNA_STUDIO_EXPECT_EQ(moved("ab|\ncd", M::Right), std::string{"ab\n|cd"});
    CNA_STUDIO_EXPECT_EQ(moved("^ab|c", M::Left), std::string{"|abc"});
    CNA_STUDIO_EXPECT_EQ(moved("ab|c", M::Right, true), std::string{"ab^c|"});
    CNA_STUDIO_EXPECT_EQ(moved("|speed_ = fast;", M::WordRight), std::string{"speed_ |= fast;"});
    CNA_STUDIO_EXPECT_EQ(moved("speed_ = fast|;", M::WordLeft), std::string{"speed_ = |fast;"});
    CNA_STUDIO_EXPECT_EQ(moved("ab\n|cd", M::WordLeft), std::string{"ab|\ncd"});
    CNA_STUDIO_EXPECT_EQ(moved("    co|de", M::LineStart), std::string{"    |code"});
    CNA_STUDIO_EXPECT_EQ(moved("    |code", M::LineStart), std::string{"|    code"});
    CNA_STUDIO_EXPECT_EQ(moved("a\nb|\nc\nd\ne", M::PageDown), std::string{"a\nb\nc\nd|\ne"});
    CNA_STUDIO_EXPECT_EQ(moved("a|b\ncd", M::Up), std::string{"|ab\ncd"});
    CNA_STUDIO_EXPECT_EQ(moved("ab\nc|d", M::Down), std::string{"ab\ncd|"});
    CNA_STUDIO_EXPECT_EQ(after("long li|ne\nx\nlong line", [](CodeCursor& c) { c.move(M::Down); c.move(M::Down); }), std::string{"long line\nx\nlong li|ne"});
}

CNA_STUDIO_TEST(LinesKeepTheirIndentationAndBracesTheirs)
{
    const auto enter = [](CodeCursor& c) { c.newLine(); };
    CNA_STUDIO_EXPECT_EQ(after("    a;|", enter), std::string{"    a;\n    |"});
    CNA_STUDIO_EXPECT_EQ(after("  if (x) {|", enter), std::string{"  if (x) {\n      |"});
    CNA_STUDIO_EXPECT_EQ(after("  {|}", enter), std::string{"  {\n      |\n  }"});
    CNA_STUDIO_EXPECT_EQ(after("    a|   b", enter), std::string{"    a\n    |b"});
    CNA_STUDIO_EXPECT_EQ(after("  |  a", enter), std::string{"  \n  |a"});
    CNA_STUDIO_EXPECT_EQ(after("{\n        |", [](CodeCursor& c) { c.type("}"); }), std::string{"{\n    }|"});
    CNA_STUDIO_EXPECT_EQ(after("a |", [](CodeCursor& c) { c.type("}"); }), std::string{"a }|"});
}

CNA_STUDIO_TEST(BackspaceTakesACharacterAWordOrALevelOfIndentation)
{
    CNA_STUDIO_EXPECT_EQ(after("a\u010d|", [](CodeCursor& c) { c.backspace(); }), std::string{"a|"});
    CNA_STUDIO_EXPECT_EQ(after("      |a", [](CodeCursor& c) { c.backspace(); }), std::string{"    |a"});
    CNA_STUDIO_EXPECT_EQ(after("ab\n|cd", [](CodeCursor& c) { c.backspace(); }), std::string{"ab|cd"});
    CNA_STUDIO_EXPECT_EQ(after("one two|", [](CodeCursor& c) { c.backspace(true); }), std::string{"one |"});
    CNA_STUDIO_EXPECT_EQ(after("|one two", [](CodeCursor& c) { c.erase(true); }), std::string{"|two"});
    CNA_STUDIO_EXPECT_EQ(after("o^ne t|wo", [](CodeCursor& c) { c.erase(); }), std::string{"o|wo"});
    CNA_STUDIO_EXPECT_EQ(after("|", [](CodeCursor& c) { c.backspace(); c.erase(); }), std::string{"|"});
}

CNA_STUDIO_TEST(WholeLinesAreIndentedCommentedMovedAndCut)
{
    CNA_STUDIO_EXPECT_EQ(after("a|b", [](CodeCursor& c) { c.indent(); }), std::string{"a   |b"});
    CNA_STUDIO_EXPECT_EQ(after("^a\n\nb|\nc", [](CodeCursor& c) { c.indent(); }), std::string{"^    a\n\n    b|\nc"});
    CNA_STUDIO_EXPECT_EQ(after("^    a\n  b\n|c", [](CodeCursor& c) { c.unindent(); }), std::string{"^a\nb|\nc"});
    CNA_STUDIO_EXPECT_EQ(after("\ta|", [](CodeCursor& c) { c.unindent(); }), std::string{"a|"});
    CNA_STUDIO_EXPECT_EQ(after("  a|b", [](CodeCursor& c) { c.toggleComment(); }), std::string{"  // a|b"});
    CNA_STUDIO_EXPECT_EQ(after("  // a|b", [](CodeCursor& c) { c.toggleComment(); }), std::string{"  a|b"});
    CNA_STUDIO_EXPECT_EQ(after("^  a\n    // b|", [](CodeCursor& c) { c.toggleComment(); }), std::string{"^  // a\n  //   // b|"});
    CNA_STUDIO_EXPECT_EQ(after("a\nb|\nc", [](CodeCursor& c) { c.moveLines(false); }), std::string{"b|\na\nc"});
    CNA_STUDIO_EXPECT_EQ(after("^a\nb|\nc", [](CodeCursor& c) { c.moveLines(true); }), std::string{"c\n^a\nb|"});
    CNA_STUDIO_EXPECT_EQ(after("a\nb|\nc", [](CodeCursor& c) { CNA_STUDIO_EXPECT_EQ(c.cut(), std::string{"b\n"}); }), std::string{"a\n|c"});
    CNA_STUDIO_EXPECT_EQ(after("a\nb|", [](CodeCursor& c) { CNA_STUDIO_EXPECT_EQ(c.cut(), std::string{"b\n"}); }), std::string{"a|"});
}

CNA_STUDIO_TEST(EachCommandIsOneStepOfUndoAndTypingIsJoined)
{
    const std::string start = "^a\nb|";
    for (const auto& action : {+[](CodeCursor& c) { c.indent(); }, +[](CodeCursor& c) { c.toggleComment(); }, +[](CodeCursor& c) { c.insert("x\ny"); }, +[](CodeCursor& c) { c.newLine(); }})
    {
        Page page{start};
        action(page.cursor);
        CNA_STUDIO_EXPECT(page.text.bytes() != "a\nb");
        CNA_STUDIO_EXPECT(page.cursor.undo());
        CNA_STUDIO_EXPECT_EQ(page.text.bytes(), std::string{"a\nb"});
    }
    Page page{"|"};
    for (const char* key : {"a", "b", "c"}) { page.cursor.type(key); }
    CNA_STUDIO_EXPECT(page.cursor.undo());
    CNA_STUDIO_EXPECT_EQ(page.shown(), std::string{"|"});
    CNA_STUDIO_EXPECT(page.cursor.redo());
    CNA_STUDIO_EXPECT_EQ(page.shown(), std::string{"abc|"});
}
