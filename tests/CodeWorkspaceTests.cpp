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
