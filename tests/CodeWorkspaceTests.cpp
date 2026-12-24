// SPDX-License-Identifier: MS-PL
#include "TestHarness.hpp"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>

#include "CNA/Studio/Editor/CodeWorkspace.hpp"
#include "CNA/Studio/Editor/EditorSession.hpp"

using namespace CNA::Studio;
using namespace CNA::Studio::Editor;
namespace fs = std::filesystem;

namespace
{
    std::string read(const fs::path& path)
    {
        std::ifstream stream{path, std::ios::binary};
        return {std::istreambuf_iterator<char>{stream}, {}};
    }
    void write(const fs::path& path, const std::string& text) { fs::create_directories(path.parent_path()); std::ofstream{path, std::ios::binary} << text; }

    struct Opened
    {
        explicit Opened(const std::string& name) : folder(fs::temp_directory_path() / ("cna-studio-code-" + name))
        {
            fs::remove_all(folder);
            CNA_STUDIO_EXPECT(session.createProject("Game", (folder / "Game").string(), "game-3d").empty());
            root = session.studio().getProject().getRootPath();
            code.serverExecutable = "-";
            write(root / "Source/A.cpp", "int a = 1;\r\nint b = 2;\r\n");
            write(root / "Source/B.hpp", "extern int a;\n");
        }
        ~Opened() { fs::remove_all(folder); }
        void pollUntilLooked()
        {
            const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds{1100};
            while (std::chrono::steady_clock::now() < end) { code.poll(); std::this_thread::sleep_for(std::chrono::milliseconds{20}); }
        }
        fs::path folder, root;
        EditorSession session;
        CodeWorkspace code{session};
    };
}

CNA_STUDIO_TEST(TheProjectsOwnTextFilesAreListedAndBuildOutputIsNot)
{
    Opened it{"list"};
    write(it.root / "build/linux/generated.cpp", "");
    const auto files = it.code.projectFiles();
    const auto has = [&](const char* name) { return std::find(files.begin(), files.end(), name) != files.end(); };
    CNA_STUDIO_EXPECT(has("Source/A.cpp") && has("Source/B.hpp") && has("CMakeLists.txt"));
    CNA_STUDIO_EXPECT(!has("build/linux/generated.cpp") && !has("Game.cnaproject"));
    CNA_STUDIO_EXPECT_EQ(files.front(), std::string{"Source/A.cpp"});
}

CNA_STUDIO_TEST(AFileOpensOnceIsSavedAsItWasWrittenAndClosed)
{
    Opened it{"open"};
    CodeFile* a = it.code.open("Source/A.cpp", TextPosition{1, 4});
    CNA_STUDIO_EXPECT(a != nullptr && it.code.active() == a);
    CNA_STUDIO_EXPECT(it.code.open((it.root / "Source/A.cpp").string()) == a);
    CNA_STUDIO_EXPECT(a->cursor.caret() == (TextPosition{1, 4}));
    a->cursor.type("x");
    a->cursor.move(CodeMotion::LineEnd);
    a->cursor.newLine();
    CNA_STUDIO_EXPECT(it.code.isModified());
    CNA_STUDIO_EXPECT_EQ(it.code.saveAll(), std::string{});
    CNA_STUDIO_EXPECT(!it.code.isModified());
    CNA_STUDIO_EXPECT_EQ(read(it.root / "Source/A.cpp"), std::string{"int a = 1;\r\nint xb = 2;\r\n\r\n"});
    CodeFile* b = it.code.open("Source/B.hpp");
    it.code.close(b);
    CNA_STUDIO_EXPECT(it.code.active() == a && it.code.files().size() == 1);
    std::string problem;
    CNA_STUDIO_EXPECT(it.code.open("Source/None.cpp", {}, &problem) == nullptr && !problem.empty());
    write(it.root / "Source/Binary.cpp", std::string{"\xff\xfe\x00", 3});
    CNA_STUDIO_EXPECT(it.code.open("Source/Binary.cpp", {}, &problem) == nullptr);
}

CNA_STUDIO_TEST(AFileOutsideTheProjectIsOnlyRead)
{
    Opened it{"outside"};
    write(it.folder / "Sdk.hpp", "class Sdk;\n");
    CodeFile* file = it.code.open((it.folder / "Sdk.hpp").string());
    CNA_STUDIO_EXPECT(file != nullptr && file->readOnly);
    CNA_STUDIO_EXPECT(!it.code.save(*file).empty());
}

CNA_STUDIO_TEST(WhatAnotherProgramWritesIsTakenUnlessItWouldLoseChanges)
{
    Opened it{"changed"};
    CodeFile* a = it.code.open("Source/A.cpp");
    CodeFile* b = it.code.open("Source/B.hpp");
    b->cursor.type("// mine\n");
    std::this_thread::sleep_for(std::chrono::milliseconds{20});
    write(it.root / "Source/A.cpp", "int c;\r\n");
    write(it.root / "Source/B.hpp", "// theirs\n");
    it.pollUntilLooked();
    CNA_STUDIO_EXPECT_EQ(a->text.line(0), std::string{"int c;"});
    CNA_STUDIO_EXPECT(!a->text.isModified() && !a->changedOutside);
    CNA_STUDIO_EXPECT(b->changedOutside && b->text.isModified());
    CNA_STUDIO_EXPECT_EQ(b->text.line(0), std::string{"// mine"});
    CNA_STUDIO_EXPECT_EQ(it.code.save(*b), std::string{});
    CNA_STUDIO_EXPECT(!b->changedOutside);
}

CNA_STUDIO_TEST(TheProjectIsSearchedWithItsUnsavedText)
{
    Opened it{"search"};
    CodeFile* a = it.code.open("Source/A.cpp");
    a->cursor.type("int needle; ");
    const auto found = it.code.findInFiles({.text = "Needle"});
    CNA_STUDIO_EXPECT_EQ(found.size(), std::size_t{1});
    CNA_STUDIO_EXPECT(found.front().file == "Source/A.cpp" && found.front().range.start == (TextPosition{0, 4}));
    CNA_STUDIO_EXPECT(it.code.findInFiles({.text = "Needle", .matchCase = true}).empty());
    CNA_STUDIO_EXPECT_EQ(it.code.findInFiles({.text = "int"}).size(), std::size_t{4});
}

CNA_STUDIO_TEST(AnotherProjectClosesTheFilesOfThisOne)
{
    Opened it{"switch"};
    (void)it.code.open("Source/A.cpp");
    CNA_STUDIO_EXPECT(it.session.createProject("Other", (it.folder / "Other").string(), "game-3d").empty());
    it.code.poll();
    CNA_STUDIO_EXPECT(it.code.files().empty() && it.code.active() == nullptr);
}

CNA_STUDIO_TEST(ADebuggerIsAskedAboutTheWholeNameButNeverToCallAnything)
{
    TextDocument text;
    CNA_STUDIO_EXPECT(text.load("a = body.at->x + std::pi * find(3).size; 42; .b\n"));
    const auto at = [&](std::size_t byte) { return studioExpressionAt(text, {0, byte}); };
    CNA_STUDIO_EXPECT_EQ(at(0), std::string{"a"});
    CNA_STUDIO_EXPECT_EQ(at(5), std::string{"body"});
    CNA_STUDIO_EXPECT_EQ(at(9), std::string{"body.at"});
    CNA_STUDIO_EXPECT_EQ(at(13), std::string{"body.at->x"});
    CNA_STUDIO_EXPECT_EQ(at(22), std::string{"std::pi"});
    CNA_STUDIO_EXPECT(at(36).empty());  // size of what find() would return.
    CNA_STUDIO_EXPECT(at(42).empty() && at(47).empty());
}

CNA_STUDIO_TEST(BreakpointsAreThereAgainInTheNextRunAndFollowWhatOtherProgramsWrite)
{
    Opened it{"breakpoints"};
    const fs::path kept = it.folder / "config/breakpoints.json";
    const std::string source = (it.root / "Source/A.cpp").lexically_normal().string();
    write(kept, "{\"projects\": {\"/another\": {\"x.cpp\": [3]}}}");
    {
        CodeWorkspace code{it.session};
        code.serverExecutable = "-";
        code.breakpointFile = kept.string();
        CNA_STUDIO_EXPECT(code.open("Source/A.cpp", TextPosition{1, 0}) != nullptr);
        code.toggleBreakpoint();
        CNA_STUDIO_EXPECT(it.session.game().breakpoints().contains(source, 1));
        (void)code.active()->text.replace({{0, 0}, {0, 0}}, "// one\n");
        CNA_STUDIO_EXPECT(it.session.game().breakpoints().in(source) == Breakpoints::Lines{2});
        CNA_STUDIO_EXPECT(code.save(*code.active()).empty());

        std::this_thread::sleep_for(std::chrono::milliseconds{20});
        write(source, "int a = 1;\nint c = 3;\nint d = 4;\nint e = 5;\n");
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds{1100};
        while (std::chrono::steady_clock::now() < end) { code.poll(); std::this_thread::sleep_for(std::chrono::milliseconds{20}); }
        CNA_STUDIO_EXPECT(code.active()->text.bytes().find("int e") != std::string::npos);
        CNA_STUDIO_EXPECT(it.session.game().breakpoints().in(source) == Breakpoints::Lines{2});
    }
    CNA_STUDIO_EXPECT(read(kept).find("/another") != std::string::npos && read(kept).find("Source/A.cpp") != std::string::npos);
    it.session.game().breakpoints().clear();
    CodeWorkspace again{it.session};
    again.serverExecutable = "-";
    again.breakpointFile = kept.string();
    again.poll();
    CNA_STUDIO_EXPECT(it.session.game().breakpoints().in(source) == Breakpoints::Lines{2});
}

CNA_STUDIO_TEST(CodeThatWasNotSavedComesBackAfterACrash)
{
    Opened it{"unsaved"};
    it.session.recovery().setDirectory((it.folder / "recovery").string());
    it.session.recovery().setIntervalSeconds(0.01);
    const auto kept = [&] {
        std::error_code none;
        std::size_t files = 0;
        for (const auto& entry : fs::directory_iterator{it.folder / "recovery", none}) { files += entry.path().extension() == ".cnacode" ? 1 : 0; }
        return files;
    };
    const std::string saved = read(it.root / "Source/A.cpp");
    CodeFile* a = it.code.open("Source/A.cpp", TextPosition{0, 0});
    a->cursor.type("\xc3\xa1\t");
    const std::string written = a->text.bytes();
    it.pollUntilLooked();
    CNA_STUDIO_EXPECT_EQ(kept(), std::size_t{1});
    {
        // What the next start finds; the first one, which would clean up, is still there.
        CodeWorkspace next{it.session};
        next.serverExecutable = "-";
        next.poll();
        CNA_STUDIO_EXPECT(next.unsavedCode().has_value());
        if (!next.unsavedCode()) { return; }
        CNA_STUDIO_EXPECT_EQ(next.unsavedCode()->files.size(), std::size_t{1});
        next.recoverCode();
        CodeFile* back = next.active();
        CNA_STUDIO_EXPECT(back != nullptr && back->name == "Source/A.cpp" && back->text.isModified());
        CNA_STUDIO_EXPECT_EQ(back->text.bytes(), written);
        CNA_STUDIO_EXPECT_EQ(read(it.root / "Source/A.cpp"), saved);
        CNA_STUDIO_EXPECT(back->cursor.undo());
        CNA_STUDIO_EXPECT_EQ(back->text.bytes(), saved);
        CNA_STUDIO_EXPECT(back->cursor.redo());
        CNA_STUDIO_EXPECT_EQ(next.saveAll(), std::string{});
    }
    // Saved, so there is nothing left to offer.
    CNA_STUDIO_EXPECT_EQ(kept(), std::size_t{0});
}
