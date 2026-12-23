// SPDX-License-Identifier: MS-PL
#include "TestHarness.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <thread>

#include "CNA/Studio/Code/Breakpoints.hpp"
#include "CNA/Studio/Code/DebugAdapter.hpp"

using namespace CNA::Studio;
namespace fs = std::filesystem;

namespace
{
    using State = DebugAdapter::State;
    using Reason = DebugAdapter::Reason;

    const std::string kSource = fs::path{CNA_STUDIO_TEST_DEBUGGED_SOURCE}.lexically_normal().string();

    std::size_t lineOf(const std::string& comment)
    {
        std::ifstream stream{kSource};
        std::string line;
        for (std::size_t number = 0; std::getline(stream, line); ++number) { if (line.ends_with("// " + comment)) { return number; } }
        CNA_STUDIO_EXPECT(!"there is such a line");
        return 0;
    }

    struct Session
    {
        explicit Session(std::vector<std::string> debugger) : debugger_(std::move(debugger)) { adapter.onOutput = [this](const std::string& text) { said += text; }; }
        bool start(const std::string& argument, const std::string& program = CNA_STUDIO_TEST_DEBUGGED) { return adapter.start({debugger_}, {program, {argument}, fs::temp_directory_path().string()}, breakpoints); }
        bool until(const std::function<bool()>& done)
        {
            const auto end = std::chrono::steady_clock::now() + std::chrono::seconds{30};
            while (!done())
            {
                if (std::chrono::steady_clock::now() > end) { std::cerr << "state " << static_cast<int>(adapter.state()) << ", problem '" << adapter.problem() << "'\n"; return false; }
                adapter.poll();
                std::this_thread::sleep_for(std::chrono::milliseconds{2});
            }
            return true;
        }
        /** @brief Until it is halted anew and its calls are known. */
        bool halts() { return until([&] { return !adapter.isActive() || (adapter.isHalted() && !adapter.frames().empty()); }) && adapter.isHalted(); }
        std::size_t line() const { return adapter.frames().empty() ? std::string::npos : adapter.frames().front().line; }
        std::vector<DebugVariable> locals(std::size_t frame = 0)
        {
            std::optional<std::vector<DebugVariable>> found;
            adapter.locals(adapter.frames()[frame].id, [&](const auto& variables) { found = variables; });
            CNA_STUDIO_EXPECT(until([&] { return found.has_value(); }));
            return found.value_or(std::vector<DebugVariable>{});
        }
        std::pair<bool, DebugVariable> value(const std::string& expression, std::size_t frame = 0)
        {
            std::optional<std::pair<bool, DebugVariable>> found;
            adapter.evaluate(expression, adapter.frames()[frame].id, false, [&](bool known, const DebugVariable& variable) { found = std::pair{known, variable}; });
            CNA_STUDIO_EXPECT(until([&] { return found.has_value(); }));
            return found.value_or(std::pair{false, DebugVariable{}});
        }

        Breakpoints breakpoints;
        DebugAdapter adapter;
        std::string said;

    private:
        std::vector<std::string> debugger_;
    };

    /** @brief With every debugger this machine has. */
    void withEach(const std::function<void(Session&)>& test, bool andOlder = false)
    {
        auto debuggers = findDebuggers();
        if (andOlder && !debuggers.empty() && debuggers.front().back() == "-i=dap")
        {
            // GDB 16 made to refuse, as 14 and 15 do, what comes while the program runs.
            std::vector<std::string> older = debuggers.front();
            older.insert(older.end() - 1, {"-iex", "python import gdb.dap, gdb.dap.server as s; "
                                                   "[s._commands.update({name: s._check_not_running(s._commands[name])}) for name in ('setBreakpoints', 'setExceptionBreakpoints')]; "
                                                   "print('older')"});
            debuggers.push_back(older);
        }
        if (debuggers.empty()) { std::cout << "    no debugger here: not tested\n"; }
        for (const auto& debugger : debuggers)
        {
            std::cout << "    " << debugger.front() << "\n";
            Session session{debugger};
            test(session);
        }
    }

    const DebugVariable* named(const std::vector<DebugVariable>& variables, const std::string& name)
    {
        for (const DebugVariable& variable : variables) { if (variable.name == name) { return &variable; } }
        return nullptr;
    }
}

CNA_STUDIO_TEST(BreakpointsMoveWithTheTextAndGoWithTheirLine)
{
    TextDocument text;
    CNA_STUDIO_EXPECT(text.load("zero\none\ntwo\nthree\nfour\n"));
    Breakpoints points;
    text.addListener([&](const TextChange& change) { points.edited("/a.cpp", change); });
    points.set("/a.cpp", {1, 3});
    points.set("/b.cpp", {3});
    const auto are = [&](Breakpoints::Lines lines) { return points.in("/a.cpp") == lines; };

    (void)text.replace({{1, 3}, {1, 3}}, "\n");
    CNA_STUDIO_EXPECT(are({1, 4}));  // A new line below it.
    (void)text.replace({{1, 0}, {1, 0}}, "new\n");
    CNA_STUDIO_EXPECT(are({2, 5}));  // One above.
    (void)text.replace({{0, 0}, {1, 0}}, "");
    CNA_STUDIO_EXPECT(are({1, 4}));
    (void)text.replace({{1, 0}, {1, 3}}, "1\n1");
    CNA_STUDIO_EXPECT(are({1, 5}));
    (void)text.replace({{1, 0}, {2, 0}}, "");
    CNA_STUDIO_EXPECT(are({4}));     // Its own line is gone.
    CNA_STUDIO_EXPECT_EQ(text.line(4), std::string{"three"});
    CNA_STUDIO_EXPECT(points.in("/b.cpp") == Breakpoints::Lines{3});
}

CNA_STUDIO_TEST(BreakpointsAreKeptByPathInTheProject)
{
    Breakpoints points;
    points.set("/home/me/Game/Source/A.cpp", {0, 11});
    points.set("/usr/include/stdio.h", {5});
    const JsonValue kept = points.toJson("/home/me/Game");
    CNA_STUDIO_EXPECT_EQ(Json::write(kept, false), std::string{"{\"Source/A.cpp\":[1,12]}"});
    Breakpoints again;
    again.fromJson(kept, "/elsewhere/Game");
    CNA_STUDIO_EXPECT(again.in("/elsewhere/Game/Source/A.cpp") == (Breakpoints::Lines{0, 11}) && again.files().size() == 1);
    again.fromJson(Json::parse("{\"../x.cpp\": [1], \"/x.cpp\": [1], \"y.cpp\": 3, \"z.cpp\": [0, -1, \"a\", 2]}").value, "/elsewhere/Game");
    CNA_STUDIO_EXPECT(again.files().size() == 1 && again.in("/elsewhere/Game/z.cpp") == Breakpoints::Lines{1});
    again.fromJson(JsonValue{}, "/elsewhere/Game");
    CNA_STUDIO_EXPECT(again.files().empty());
}

CNA_STUDIO_TEST(ADebuggedProgramStopsAtBreakpointsAndShowsItsVariables)
{
    withEach([](Session& it) {
        const std::size_t inside = lineOf("in walk"), call = lineOf("the call");
        it.breakpoints.set(kSource, {inside});
        CNA_STUDIO_EXPECT(it.start("two words"));
        CNA_STUDIO_EXPECT(it.halts());
        CNA_STUDIO_EXPECT(it.adapter.reason() == Reason::Breakpoint);
        CNA_STUDIO_EXPECT_EQ(it.line(), inside);
        CNA_STUDIO_EXPECT(it.adapter.frames().size() >= 2 && it.adapter.frames()[1].line == call && it.adapter.frames()[0].function.find("walk") != std::string::npos);
        CNA_STUDIO_EXPECT_EQ(it.adapter.frames()[0].path, kSource);
        CNA_STUDIO_EXPECT(it.adapter.isReachable(kSource, inside));

        const auto here = it.locals(), above = it.locals(1);
        CNA_STUDIO_EXPECT(named(here, "step") != nullptr && named(here, "step")->value == "1");
        CNA_STUDIO_EXPECT(named(here, "twice") != nullptr && named(here, "this") != nullptr && named(here, "this")->parts != 0);
        CNA_STUDIO_EXPECT(named(above, "total") != nullptr && named(above, "total")->value == "0" && named(above, "walker") != nullptr);
        std::optional<std::vector<DebugVariable>> parts;
        it.adapter.variables(named(above, "walker")->parts, [&](const auto& found) { parts = found; });
        CNA_STUDIO_EXPECT(it.until([&] { return parts.has_value(); }));
        CNA_STUDIO_EXPECT(parts && named(*parts, "speed") != nullptr && named(*parts, "speed")->value == "3" && named(*parts, "at") != nullptr && !named(*parts, "at")->value.empty());

        CNA_STUDIO_EXPECT(it.value("speed * 2").first && it.value("speed * 2").second.value == "6");
        CNA_STUDIO_EXPECT_EQ(it.value("total", 1).second.value, std::string{"0"});
        const auto unknown = it.value("nothing_of_that_name");
        CNA_STUDIO_EXPECT(!unknown.first && !unknown.second.value.empty());

        it.adapter.stepOver();
        CNA_STUDIO_EXPECT(!it.adapter.isHalted() && it.halts() && it.adapter.reason() == Reason::Step);
        CNA_STUDIO_EXPECT_EQ(it.line(), inside + 1);
        CNA_STUDIO_EXPECT_EQ(it.value("at.x").second.value, std::string{"4.5"});
        it.adapter.stepOut();
        CNA_STUDIO_EXPECT(it.halts() && it.adapter.frames()[0].function.find("main") != std::string::npos);
        it.adapter.resume();
        CNA_STUDIO_EXPECT(it.halts() && it.locals().size() >= 2);
        CNA_STUDIO_EXPECT_EQ(it.value("step").second.value, std::string{"2"});

        it.breakpoints.set(kSource, {call});
        it.adapter.setBreakpoints(it.breakpoints);
        it.adapter.resume();
        CNA_STUDIO_EXPECT(it.halts());
        CNA_STUDIO_EXPECT_EQ(it.line(), call);
        it.adapter.stepInto();
        CNA_STUDIO_EXPECT(it.halts() && it.adapter.frames()[0].function.find("walk") != std::string::npos);
        it.breakpoints.clear();
        it.adapter.setBreakpoints(it.breakpoints);
        it.adapter.resume();
        CNA_STUDIO_EXPECT(it.until([&] { return !it.adapter.isActive(); }));
        CNA_STUDIO_EXPECT(it.adapter.state() == State::Ended && it.adapter.exitCode() == 0 && it.adapter.endedBy().empty());
        CNA_STUDIO_EXPECT(it.said.find("told: two words") != std::string::npos);
    });
}

CNA_STUDIO_TEST(ARunningProgramIsPausedAndGivenABreakpointAndStopped)
{
    withEach([](Session& it) {
        CNA_STUDIO_EXPECT(it.start("wait here"));
        CNA_STUDIO_EXPECT(it.until([&] { return it.said.find("told") != std::string::npos; }));
        std::this_thread::sleep_for(std::chrono::milliseconds{100});
        it.adapter.pause();
        CNA_STUDIO_EXPECT(it.halts() && it.adapter.reason() == Reason::Pause);
        it.adapter.resume();
        const std::size_t waiting = lineOf("waiting");
        it.breakpoints.set(kSource, {0, waiting});
        it.adapter.setBreakpoints(it.breakpoints);
        CNA_STUDIO_EXPECT(it.halts() && it.adapter.reason() == Reason::Breakpoint);
        CNA_STUDIO_EXPECT_EQ(it.line(), waiting);
        // Taken away again while it runs, it stops nowhere; and nobody saw it halt for that.
        it.adapter.resume();
        CNA_STUDIO_EXPECT(it.halts());
        it.breakpoints.clear();
        it.adapter.setBreakpoints(it.breakpoints);
        it.adapter.resume();
        std::this_thread::sleep_for(std::chrono::milliseconds{100});
        it.adapter.setStopAtExceptions(true);
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds{700};
        while (std::chrono::steady_clock::now() < end) { it.adapter.poll(); CNA_STUDIO_EXPECT(!it.adapter.isHalted()); std::this_thread::sleep_for(std::chrono::milliseconds{2}); }
        it.adapter.pause();
        CNA_STUDIO_EXPECT(it.halts() && it.adapter.reason() == Reason::Pause);
        it.adapter.stop();
        CNA_STUDIO_EXPECT(it.adapter.state() == State::Idle && it.adapter.frames().empty());
    }, true);
}

CNA_STUDIO_TEST(AProgramWhosePathHasSpacesIsDebugged)
{
    const fs::path folder = fs::temp_directory_path() / "a debugged 'game'";
    fs::create_directories(folder);
    fs::copy_file(CNA_STUDIO_TEST_DEBUGGED, folder / "My Game", fs::copy_options::overwrite_existing);
    withEach([&](Session& it) {
        CNA_STUDIO_EXPECT(it.start("two words", (folder / "My Game").string()));
        CNA_STUDIO_EXPECT(it.until([&] { return !it.adapter.isActive(); }) && it.adapter.state() == State::Ended);
        CNA_STUDIO_EXPECT(it.said.find("told: two words") != std::string::npos);
    });
    fs::remove_all(folder);
}

CNA_STUDIO_TEST(ACrashIsShownWhereItHappens)
{
    withEach([](Session& it) {
        CNA_STUDIO_EXPECT(it.start("crash"));
        CNA_STUDIO_EXPECT(it.halts() && it.adapter.reason() == Reason::Signal);
        CNA_STUDIO_EXPECT_EQ(it.adapter.detail(), std::string{"SIGSEGV"});
        CNA_STUDIO_EXPECT_EQ(it.line(), lineOf("the crash"));
        it.adapter.resume();
        CNA_STUDIO_EXPECT(it.until([&] { return !it.adapter.isActive(); }));
        CNA_STUDIO_EXPECT(it.adapter.state() == State::Ended);
        CNA_STUDIO_EXPECT_EQ(it.adapter.endedBy(), std::string{"SIGSEGV"});
    });
}

CNA_STUDIO_TEST(ExceptionsStopTheProgramWhenAskedAndTheExitCodeIsKept)
{
    withEach([](Session& it) {
        CNA_STUDIO_EXPECT(it.start("throw") && it.until([&] { return !it.adapter.isActive(); }) && it.adapter.state() == State::Ended);
        it.adapter.setStopAtExceptions(true);
        CNA_STUDIO_EXPECT(it.start("throw") && it.halts());
        CNA_STUDIO_EXPECT(it.adapter.reason() == Reason::Exception);
        const auto& frames = it.adapter.frames();
        CNA_STUDIO_EXPECT(std::any_of(frames.begin(), frames.end(), [](const DebugFrame& frame) { return frame.path == kSource; }));
        CNA_STUDIO_EXPECT(it.start("seven") && it.until([&] { return !it.adapter.isActive(); }));
        CNA_STUDIO_EXPECT_EQ(it.adapter.exitCode(), 7);
    });
}

CNA_STUDIO_TEST(WhatIsNoDebuggerIsPassedOverAndSaidWhenItIsTheOnlyOne)
{
    DebugAdapter adapter;
    const DebugProgram program{CNA_STUDIO_TEST_DEBUGGED, {}, fs::temp_directory_path().string()};
    CNA_STUDIO_EXPECT(!adapter.start({}, program, {}) && adapter.state() == State::Failed && adapter.problem().find("No debugger") != std::string::npos);
    CNA_STUDIO_EXPECT(adapter.start({{"/bin/false"}, {"/does/not/exist"}}, program, {}));
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds{10};
    while (adapter.isActive() && std::chrono::steady_clock::now() < end) { adapter.poll(); std::this_thread::sleep_for(std::chrono::milliseconds{2}); }
    CNA_STUDIO_EXPECT(adapter.state() == State::Failed && !adapter.problem().empty());

    auto debuggers = findDebuggers();
    if (debuggers.empty()) { return; }
    debuggers.insert(debuggers.begin(), {"/bin/false"});
    CNA_STUDIO_EXPECT(adapter.start(debuggers, program, {}));
    while (adapter.isActive() && std::chrono::steady_clock::now() < end + std::chrono::seconds{20}) { adapter.poll(); std::this_thread::sleep_for(std::chrono::milliseconds{2}); }
    CNA_STUDIO_EXPECT(adapter.state() == State::Ended);

    CNA_STUDIO_EXPECT(!adapter.start(findDebuggers(), {"/does/not/exist", {}, "/"}, {}) && adapter.state() == State::Failed);
    CNA_STUDIO_EXPECT(adapter.problem().find("/does/not/exist") != std::string::npos);
}
