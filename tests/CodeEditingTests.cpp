// SPDX-License-Identifier: MS-PL
#include "TestHarness.hpp"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <thread>

#include "CNA/Studio/Code/CppHighlighter.hpp"
#include "CNA/Studio/Code/LanguageServer.hpp"
#include "CNA/Studio/Code/TextDocument.hpp"

using namespace CNA::Studio;

namespace
{
    TextDocument textOf(std::string_view bytes)
    {
        TextDocument document;
        CNA_STUDIO_EXPECT(document.load(bytes));
        return document;
    }

    std::string kindsOf(std::string_view line, const std::vector<CodeToken>& tokens)
    {
        std::string text;
        for (const CodeToken& token : tokens)
        {
            text += "KTFNSCP"[static_cast<std::size_t>(token.kind)];
            text += ":" + std::string{line.substr(token.start, token.length)} + " ";
        }
        return text;
    }
}

CNA_STUDIO_TEST(ATextFileComesBackByteForByte)
{
    for (const std::string& bytes : {std::string{}, std::string{"a"}, std::string{"a\n"}, std::string{"\n\n"}, std::string{"a\r\nb\nc\rd"},
                                     std::string{"\xEF\xBB\xBFint x;\r\n"}, std::string{"\tžluťoučký \xF0\x9F\x8E\xAE\n"}})
    {
        CNA_STUDIO_EXPECT(textOf(bytes).bytes() == bytes);
    }
    TextDocument document = textOf("kept");
    for (const char* wrong : {"\xFF", "\xC0\x80", "\xED\xA0\x80", "\xE2\x82", "\xF5\x80\x80\x80"})
    {
        CNA_STUDIO_EXPECT(!document.load(wrong));
    }
    CNA_STUDIO_EXPECT(document.bytes() == "kept");
}

CNA_STUDIO_TEST(NewLinesTakeTheEndingOfTheFile)
{
    TextDocument document = textOf("a\r\nb\r\nc\n");
    (void)document.replace({{0, 1}, {0, 1}}, "x\ny");
    CNA_STUDIO_EXPECT(document.bytes() == "ax\r\ny\r\nb\r\nc\n");
    (void)document.undo();
    CNA_STUDIO_EXPECT(document.bytes() == "a\r\nb\r\nc\n");
}

CNA_STUDIO_TEST(PositionsAreCountedInBytesUtf16AndColumns)
{
    // One, two, three and four bytes; one or two UTF-16 units; one column each, and a tab.
    const TextDocument document = textOf("\ta\xC5\xBE\xE2\x82\xAC\xF0\x9F\x8E\xAE!");
    CNA_STUDIO_EXPECT(document.utf16Column({0, 11}) == 6);
    CNA_STUDIO_EXPECT((document.fromUtf16(0, 6) == TextPosition{0, 11}));
    CNA_STUDIO_EXPECT(document.visualColumn({0, 11}, 4) == 8);
    CNA_STUDIO_EXPECT((document.fromVisual(0, 8, 4) == TextPosition{0, 11}));
    CNA_STUDIO_EXPECT((document.fromVisual(0, 1, 4) == TextPosition{0, 0}));  // The nearer side of the tab.
    CNA_STUDIO_EXPECT((document.fromVisual(0, 3, 4) == TextPosition{0, 1}));
    CNA_STUDIO_EXPECT((document.clamp({0, 9}) == TextPosition{0, 7}));  // Not inside the last character but one.
    CNA_STUDIO_EXPECT((document.next({0, 7}) == TextPosition{0, 11}));
    CNA_STUDIO_EXPECT((document.previous({0, 11}) == TextPosition{0, 7}));
}

CNA_STUDIO_TEST(TypingIsOneUndoAndSavingEndsIt)
{
    TextDocument document = textOf("");
    TextPosition caret;
    for (const char* key : {"a", "b", "c"}) { caret = document.replace({caret, caret}, key, true); }
    document.markSaved();
    CNA_STUDIO_EXPECT(!document.isModified());
    caret = document.replace({caret, caret}, "d", true);
    CNA_STUDIO_EXPECT(document.isModified());
    CNA_STUDIO_EXPECT((*document.undo() == TextPosition{0, 3}));
    CNA_STUDIO_EXPECT(!document.isModified() && document.line(0) == "abc");
    (void)document.undo();
    CNA_STUDIO_EXPECT(document.line(0).empty() && !document.canUndo() && document.isModified());
    (void)document.redo();
    CNA_STUDIO_EXPECT(document.line(0) == "abc" && !document.isModified());

    document.beginGroup();
    (void)document.replace({{0, 0}, {0, 1}}, "x");
    (void)document.replace({{0, 3}, {0, 3}}, "\ny");
    document.endGroup();
    (void)document.undo();
    CNA_STUDIO_EXPECT(document.bytes() == "abc");
}

CNA_STUDIO_TEST(RandomEditsUndoAndRedoExactlyAndColoursStayRight)
{
    std::mt19937 random{7};
    const auto pick = [&](std::size_t below) { return static_cast<std::size_t>(random() % below); };
    TextDocument document = textOf("int a; /* one\r\ntwo */ char b = 'c';\nauto s = R\"x(\nraw\n)x\";\r\n// end\\\nstill\n");
    CppHighlighter colours{document};
    const std::string first = document.bytes();
    std::vector<std::string> history{first};
    const std::vector<std::string> pieces{"/*", "*/", "\n", "\"", "R\"x(", ")x\"", "// c", "\\\n", "\xC5\xBE", "word ", "#define A \\\n", ""};
    for (int step = 0; step < 600; ++step)
    {
        const auto anywhere = [&] {
            const std::size_t line = pick(document.lineCount());
            return document.clamp({line, pick(document.line(line).size() + 1)});
        };
        TextRange range{anywhere(), anywhere()};
        if (pick(3) != 0) { range.end = range.start; }
        const std::int64_t revision = document.revision();
        (void)document.replace(range, pieces[pick(pieces.size())]);
        if (document.revision() == revision) { continue; }
        history.push_back(document.bytes());

        // What is remembered from before the edit has to give what reading everything anew gives.
        TextDocument copy = textOf(document.bytes());
        CppHighlighter anew{copy};
        const std::size_t line = pick(document.lineCount());
        CNA_STUDIO_EXPECT(colours.tokens(line) == anew.tokens(line));
        CNA_STUDIO_EXPECT(colours.tokens(document.lineCount() - 1) == anew.tokens(document.lineCount() - 1));
    }
    CNA_STUDIO_EXPECT(history.size() > 300);
    for (std::size_t i = history.size() - 1; i > 0; --i)
    {
        (void)document.undo();
        CNA_STUDIO_EXPECT(document.bytes() == history[i - 1]);
    }
    CNA_STUDIO_EXPECT(!document.canUndo() && !document.isModified());
    for (std::size_t i = 1; i < history.size(); ++i) { (void)document.redo(); }
    CNA_STUDIO_EXPECT(document.bytes() == history.back());
}

CNA_STUDIO_TEST(SearchGoesRoundBothWays)
{
    const TextDocument document = textOf("Speed speed\nspeedy\nspeed");
    CNA_STUDIO_EXPECT(document.findAll({"speed"}).size() == 4);
    CNA_STUDIO_EXPECT(document.findAll({"speed", true, true}).size() == 2);
    CNA_STUDIO_EXPECT((document.find({"speed", true, true}, {0, 7})->start == TextPosition{2, 0}));
    CNA_STUDIO_EXPECT((document.find({"speed", true, true}, {2, 1})->start == TextPosition{0, 6}));
    CNA_STUDIO_EXPECT((document.find({"speed", true, true}, {0, 6}, true)->start == TextPosition{2, 0}));
    CNA_STUDIO_EXPECT(!document.find({"nowhere"}, {0, 0}) && !document.find({""}, {0, 0}));
}

CNA_STUDIO_TEST(CppIsColouredAcrossLines)
{
    TextDocument document = textOf("#include <map> // list\n"
                                   "const float x = 1'000.5e-3f; Vector3 v = make(0xFe+1);\n"
                                   "auto s = u8R\"(a \" b\n"
                                   ")\" \"c\\\"d\"; /* not\n"
                                   "code */ return 'x';\n");
    CppHighlighter colours{document};
    const auto line = [&](std::size_t i) { return kindsOf(document.line(i), colours.tokens(i)); };
    CNA_STUDIO_EXPECT(line(0) == "P:#include S:<map> C:// list ");
    CNA_STUDIO_EXPECT(line(1) == "K:const T:float N:1'000.5e-3f T:Vector3 F:make N:0xFe N:1 ");
    CNA_STUDIO_EXPECT(line(2) == "T:auto S:u8R\"(a \" b ");
    CNA_STUDIO_EXPECT(line(3) == "S:)\" S:\"c\\\"d\" C:/* not ");
    CNA_STUDIO_EXPECT(line(4) == "C:code */ K:return S:'x' ");
}

CNA_STUDIO_TEST(EditingALargeFileCostsWhatIsVisible)
{
    for (const std::size_t lines : {std::size_t{1000}, std::size_t{10000}, std::size_t{100000}})
    {
        std::string bytes;
        for (std::size_t i = 0; i < lines; ++i) { bytes += "    transform().translate(direction * (speed * elapsed)); // step " + std::to_string(i) + "\n"; }
        using Clock = std::chrono::steady_clock;
        const auto milliseconds = [](Clock::duration time) { return std::chrono::duration<double, std::milli>(time).count(); };
        auto begin = Clock::now();
        TextDocument document = textOf(bytes);
        const double loading = milliseconds(Clock::now() - begin);
        CppHighlighter colours{document};
        begin = Clock::now();
        for (std::size_t i = lines - 50; i < lines; ++i) { (void)colours.tokens(i); }
        const double toTheEnd = milliseconds(Clock::now() - begin);

        // Fifty visible lines after each key, one key in ten a new line, near the top: the worst place.
        TextPosition caret{10, 4};
        const std::size_t before = colours.linesRead();
        std::vector<double> keys;
        for (int key = 0; key < 200; ++key)
        {
            begin = Clock::now();
            caret = document.replace({caret, caret}, key % 10 == 9 ? "\n" : "x", true);
            for (std::size_t i = 0; i < 50; ++i) { (void)colours.tokens(i); }
            keys.push_back(milliseconds(Clock::now() - begin));
        }
        std::sort(keys.begin(), keys.end());
        std::cout << "    " << lines << " lines: load " << loading << " ms, first look at the end " << toTheEnd << " ms, key median "
                  << keys[100] << " ms, 99th percentile " << keys[197] << " ms\n";
        // Counted, not timed: the machine is shared. Fifty to show and a few to settle.
        CNA_STUDIO_EXPECT(colours.linesRead() - before < 200 * 60);
    }
}

CNA_STUDIO_TEST(LanguageServerMessagesAreCutAtTheirLength)
{
    LspFraming framing;
    const std::string stream = LspFraming::frame("{\"a\":1}") + "Content-Type: x\r\ncontent-length: 2\r\n\r\n{}" + "noise\r\n\r\n" + LspFraming::frame("ž");
    std::vector<std::string> bodies;
    for (const char byte : stream)
    {
        for (std::string& body : framing.feed({&byte, 1})) { bodies.push_back(std::move(body)); }
    }
    CNA_STUDIO_EXPECT((bodies == std::vector<std::string>{"{\"a\":1}", "{}", "ž"}));
}

CNA_STUDIO_TEST(AMissingLanguageServerIsAStateNotAnError)
{
    LanguageServer server;
    CNA_STUDIO_EXPECT(!server.start("", "/", "") && server.state() == LanguageServer::State::Failed);
    CNA_STUDIO_EXPECT(!server.problem().empty());
    (void)server.start("/bin/true", "/", "");
    for (int i = 0; i < 500 && server.state() == LanguageServer::State::Starting; ++i)
    {
        server.poll();
        std::this_thread::sleep_for(std::chrono::milliseconds{10});
    }
    CNA_STUDIO_EXPECT(server.state() == LanguageServer::State::Failed);
    bool answered = false;
    server.hover("/x.cpp", {}, [&](const std::string& text) { answered = text.empty(); });
    CNA_STUDIO_EXPECT(answered);
}

CNA_STUDIO_TEST(ClangdCompletesDiagnosesAndFindsDefinitions)
{
    const std::string clangd = findLanguageServer();
    if (clangd.empty()) { std::cout << "    skipped: no clangd on this machine\n"; return; }

    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / ("cna studio clangd " + std::to_string(std::random_device{}()));
    fs::create_directories(root);
    const std::string header = (root / "mover.hpp").string();
    const std::string source = (root / "mover.cpp").string();
    std::ofstream{header} << "#pragma once\nstruct Mover { float speed = 3; void advance(float time); };\n";
    std::ofstream{root / "compile_commands.json"} << R"([{"directory": ")" << root.string() << R"(", "file": "mover.cpp", "arguments": ["c++", "-std=c++20", "-c", "mover.cpp"]}])";

    // Before the interesting position on its line stand characters of every length.
    TextDocument document = textOf("#include \"mover.hpp\"\nvoid Mover::advance(float time)\n{\n    /* ž€🎮 */ this->sp;\n}\n");
    LanguageServer server;
    std::vector<CodeDiagnostic> diagnostics;
    int published = 0;
    server.onDiagnostics([&](const std::string& path, const std::vector<CodeDiagnostic>& found) {
        if (path == source) { diagnostics = found; ++published; }
    });
    CNA_STUDIO_EXPECT(server.start(clangd, root.string(), root.string()));
    server.open(source, document);
    const auto until = [&](auto condition) {
        for (int i = 0; i < 3000 && !condition(); ++i)
        {
            server.poll();
            std::this_thread::sleep_for(std::chrono::milliseconds{10});
        }
        return condition();
    };
    CNA_STUDIO_EXPECT(until([&] { return !diagnostics.empty(); }));
    const std::size_t at = document.line(3).find("sp;");
    CNA_STUDIO_EXPECT(!diagnostics.empty() && diagnostics.front().severity == 1 && (diagnostics.front().range.start == TextPosition{3, at}));

    std::vector<CodeCompletion> completions;
    server.complete(source, {3, at + 2}, [&](std::vector<CodeCompletion> found) { completions = std::move(found); });
    CNA_STUDIO_EXPECT(until([&] { return !completions.empty(); }));
    const auto speed = std::find_if(completions.begin(), completions.end(), [](const CodeCompletion& c) { return c.insertText == "speed"; });
    CNA_STUDIO_EXPECT(speed != completions.end());
    if (speed != completions.end())
    {
        // Taking the offer sends the edit, and the error goes away.
        (void)document.replace(speed->replaces, speed->insertText + " = time");
        CNA_STUDIO_EXPECT(document.line(3).ends_with("this->speed = time;"));
        CNA_STUDIO_EXPECT(until([&] { return diagnostics.empty(); }));
    }

    std::vector<CodeLocation> places;
    server.definition(source, {3, at + 1}, [&](std::vector<CodeLocation> found) { places = std::move(found); });
    CNA_STUDIO_EXPECT(until([&] { return !places.empty(); }));
    CNA_STUDIO_EXPECT(!places.empty() && places.front().path == header && places.front().line == 1);

    std::string hover;
    server.hover(source, {3, at + 1}, [&](std::string text) { hover = std::move(text); });
    CNA_STUDIO_EXPECT(until([&] { return !hover.empty(); }) && hover.find("speed") != std::string::npos);

    server.stop();
    fs::remove_all(root);
}
