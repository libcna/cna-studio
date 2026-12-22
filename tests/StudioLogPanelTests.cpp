// SPDX-License-Identifier: MS-PL
/**
 * @file StudioLogPanelTests.cpp
 * @brief The first panel ported off Dear ImGui, and the machinery it needed (plan.md STUDIO-07005).
 *
 * Three things are under test here, because porting the first panel is what forced all three into
 * existence: a log model no UI owns, a scrolling region, and the shell's seam for panel content.
 * Each is checked on its own before the panel that uses them, so a failure says which one broke.
 *
 * The cases drive the real widgets through both frame passes and assert on behaviour, not pixels.
 * "Does clicking Errors hide the info lines" and "does a hundred-thousand-line log still describe
 * only a screenful" are the questions that decide whether this panel is usable; a golden image
 * answers neither.
 */

#include "TestHarness.hpp"

#include "CNA/Studio/Ui/StudioLog.hpp"
#include "CNA/Studio/Core/StudioMath.hpp"
#include "CNA/Studio/Ui/UiDrawData.hpp"
#include "CNA/Studio/Ui/UiInputState.hpp"
#include "CNA/Studio/UiCore/StudioActionRegistry.hpp"
#include "CNA/Studio/UiCore/StudioDockTree.hpp"
#include "CNA/Studio/UiCore/StudioWorkspaceStore.hpp"
#include "CNA/Studio/UiCore/UiRect.hpp"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>
#include <unordered_map>
#include "CNA/Studio/Ui/StudioUi.hpp"

#include <functional>
#include <string>
#include <vector>

using namespace CNA::Studio;

namespace
{
    constexpr float kWidth = 1280.0f;
    constexpr float kHeight = 720.0f;

}

// -------------------------------------------------------------------------------------------
// The log model
// -------------------------------------------------------------------------------------------

CNA_STUDIO_TEST(ARepeatedMessageIsOneEntryWithACount)
{
    // Four hundred identical lines is one thing that happened four hundred times. Collapsing keeps
    // the interesting lines on screen, which is the entire purpose of a console.
    StudioLog log;
    for (int i = 0; i < 400; ++i) { log.append(LogSeverity::Warning, "texture not found"); }

    CNA_STUDIO_EXPECT_EQ(log.entries().size(), std::size_t{1});
    CNA_STUDIO_EXPECT_EQ(log.entries().front().repeats, std::size_t{400});

    // And nothing is hidden: the count reaches the clipboard too.
    CNA_STUDIO_EXPECT(log.toText().find("(x400)") != std::string::npos);

    // Only *consecutive* repeats collapse. Two failures with something in between are two events,
    // and merging them would misreport the order things happened in.
    log.append(LogSeverity::Info, "loaded scene");
    log.append(LogSeverity::Warning, "texture not found");
    CNA_STUDIO_EXPECT_EQ(log.entries().size(), std::size_t{3});
}

CNA_STUDIO_TEST(TheLogIsBoundedAndSaysHowMuchItDropped)
{
    // An editor left open for a day with a noisy import can produce millions of lines. A log that
    // grew without limit would turn that into an out-of-memory crash that loses the user's scene.
    StudioLog log{16};
    for (int i = 0; i < 100; ++i) { log.append(LogSeverity::Info, "line " + std::to_string(i)); }

    CNA_STUDIO_EXPECT_EQ(log.entries().size(), std::size_t{16});
    CNA_STUDIO_EXPECT_EQ(log.droppedCount(), std::size_t{84});

    // The *most recent* lines are the ones kept: a console that discarded the newest messages to
    // preserve the oldest would be exactly backwards.
    CNA_STUDIO_EXPECT_EQ(log.entries().back().message, std::string{"line 99"});
    CNA_STUDIO_EXPECT_EQ(log.entries().front().message, std::string{"line 84"});

    // Clearing resets the dropped count as well: the history the user is now looking at is
    // complete, and saying otherwise would be false.
    log.clear();
    CNA_STUDIO_EXPECT_EQ(log.droppedCount(), std::size_t{0});
}

CNA_STUDIO_TEST(FilteringCountsAndTextAgreeWithEachOther)
{
    StudioLog log;
    log.append(LogSeverity::Trace, "a");
    log.append(LogSeverity::Info, "b");
    log.append(LogSeverity::Warning, "c");
    log.append(LogSeverity::Error, "d");

    CNA_STUDIO_EXPECT_EQ(log.countAtLeast(LogSeverity::Trace), std::size_t{4});
    CNA_STUDIO_EXPECT_EQ(log.countAtLeast(LogSeverity::Warning), std::size_t{2});
    CNA_STUDIO_EXPECT_EQ(log.countAtLeast(LogSeverity::Error), std::size_t{1});

    // Text pasted into a bug report must say what the panel said. A Copy that ignored the filter
    // would attach a hundred trace lines to a report about one error.
    const std::string errorsOnly = log.toText(LogSeverity::Error);
    CNA_STUDIO_EXPECT(errorsOnly.find('d') != std::string::npos);
    CNA_STUDIO_EXPECT(errorsOnly.find('a') == std::string::npos);
    CNA_STUDIO_EXPECT(errorsOnly.find('c') == std::string::npos);
}

// -------------------------------------------------------------------------------------------
// The panel
// -------------------------------------------------------------------------------------------

// -------------------------------------------------------------------------------------------
// Scrolling
// -------------------------------------------------------------------------------------------

// -------------------------------------------------------------------------------------------
// The migration seam
// -------------------------------------------------------------------------------------------

// -------------------------------------------------------------------------------------------
// Source, time and links on the model (plan.md STUDIO-27020)
// -------------------------------------------------------------------------------------------

CNA_STUDIO_TEST(ALineRemembersWhenItArrivedAndWhoSaidIt)
{
    StudioLog log;

    log.setNow(1.5);
    log.append(LogSeverity::Info, "the scene loaded");

    log.setNow(12.25);
    log.append(LogSeverity::Error, LogSource::Game, "null reference");

    CNA_STUDIO_EXPECT_EQ(log.entries().size(), std::size_t{2});
    CNA_STUDIO_EXPECT(log.entries()[0].source == LogSource::Studio);
    CNA_STUDIO_EXPECT(log.entries()[0].timeSeconds == 1.5);
    CNA_STUDIO_EXPECT(log.entries()[1].source == LogSource::Game);
    CNA_STUDIO_EXPECT(log.entries()[1].timeSeconds == 12.25);

    // Told, not read. A log that asked a clock would need this test to sleep to make two
    // timestamps differ, and a test that sleeps is a test that fails on a loaded machine.
    CNA_STUDIO_EXPECT(log.now() == 12.25);

    // The default source is Studio, so the hundred-odd existing call sites mean what they meant.
    CNA_STUDIO_EXPECT_EQ(log.countFrom(LogSource::Studio), std::size_t{1});
    CNA_STUDIO_EXPECT_EQ(log.countFrom(LogSource::Game), std::size_t{1});
    CNA_STUDIO_EXPECT_EQ(log.countFrom(LogSource::Build), std::size_t{0});
}

CNA_STUDIO_TEST(TwoSourcesSayingTheSameWordsAreTwoEntries)
{
    StudioLog log;
    log.append(LogSeverity::Warning, LogSource::Build, "out of memory");
    log.append(LogSeverity::Warning, LogSource::Game, "out of memory");

    // Not collapsed: a build running out of memory and a game running out of memory are two
    // events, and merging them would hide exactly the distinction a source filter exists for.
    CNA_STUDIO_EXPECT_EQ(log.entries().size(), std::size_t{2});

    // The same source, though, still collapses -- that is the behaviour this must not have broken.
    log.append(LogSeverity::Warning, LogSource::Game, "out of memory");
    CNA_STUDIO_EXPECT_EQ(log.entries().size(), std::size_t{2});
    CNA_STUDIO_EXPECT_EQ(log.entries().back().repeats, std::size_t{2});

    // And two lines pointing at different things are two lines however alike they read.
    StudioLogLink first;
    first.kind = StudioLogLink::Kind::File;
    first.path = "Content/a.png";
    StudioLogLink second = first;
    second.path = "Content/b.png";

    log.append(LogSeverity::Error, LogSource::Studio, "could not import", first);
    log.append(LogSeverity::Error, LogSource::Studio, "could not import", second);
    CNA_STUDIO_EXPECT_EQ(log.entries().size(), std::size_t{4});
}

CNA_STUDIO_TEST(ACollapsedRepeatKeepsTheTimeItStarted)
{
    StudioLog log;
    log.setNow(4.0);
    log.append(LogSeverity::Warning, "a shader would not compile");

    log.setNow(40.0);
    log.append(LogSeverity::Warning, "a shader would not compile");

    CNA_STUDIO_EXPECT_EQ(log.entries().size(), std::size_t{1});
    CNA_STUDIO_EXPECT_EQ(log.entries().front().repeats, std::size_t{2});

    // "This started at 4 s and has happened twice" is the useful reading. The last occurrence is
    // always approximately now, so stamping it with 40 would be recording nothing.
    CNA_STUDIO_EXPECT(log.entries().front().timeSeconds == 4.0);
}

CNA_STUDIO_TEST(PastedLogTextCarriesTheTimeAndTheSource)
{
    StudioLog log;
    log.setNow(2.5);
    log.append(LogSeverity::Error, LogSource::Game, "null reference");

    const std::string line = StudioLog::toTextLine(log.entries().front());
    CNA_STUDIO_EXPECT(line.find("2.500") != std::string::npos);
    CNA_STUDIO_EXPECT(line.find("[error]") != std::string::npos);
    CNA_STUDIO_EXPECT(line.find("[game]") != std::string::npos);
    CNA_STUDIO_EXPECT(line.find("null reference") != std::string::npos);

    // A pasted log is read by somebody who was not there: without the time and the source it is a
    // list of sentences, and most bug reports turn on which of them came first and who said it.
    CNA_STUDIO_EXPECT_EQ(log.toText(), line + "\n");
}

// -------------------------------------------------------------------------------------------
// The panel's new controls (plan.md STUDIO-27020)
// -------------------------------------------------------------------------------------------


// -------------------------------------------------------------------------------------------
// Very large logs (plan.md STUDIO-27021)
// -------------------------------------------------------------------------------------------


