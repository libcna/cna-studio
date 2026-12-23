#pragma once

/**
 * @file DebugAdapter.hpp
 * @brief Runs a program under GDB or LLDB: breakpoints, steps, the call stack and variables.
 *
 * Both speak the debug adapter protocol, as `gdb -i=dap` (from GDB 14) and `lldb-dap`. The debugger
 * is a process of its own and the debugged program is its child. Nothing here waits for either:
 * answers come through callbacks from @ref poll.
 *
 * Lines count from 0, as in TextDocument.
 *
 * SPDX-License-Identifier: MS-PL
 */

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "CNA/Studio/Code/Breakpoints.hpp"
#include "CNA/Studio/Code/ToolProcess.hpp"
#include "CNA/Studio/Core/Json.hpp"

namespace CNA::Studio
{
    struct DebugProgram
    {
        std::string executable;
        std::vector<std::string> arguments;
        std::string directory;
    };

    /** @brief One call of the call stack, the innermost first. */
    struct DebugFrame
    {
        std::int64_t id = 0;
        std::string function;
        std::string path;  ///< Empty without debug information.
        std::size_t line = 0;
    };

    struct DebugVariable
    {
        std::string name, value, type;
        std::int64_t parts = 0;  ///< For DebugAdapter::variables; 0 when it has none.
    };

    /** @brief The commands of the debuggers on the PATH, the preferred first. */
    [[nodiscard]] std::vector<std::vector<std::string>> findDebuggers();

    class DebugAdapter
    {
    public:
        enum class State
        {
            Idle,
            Starting,
            Running,
            Halted,
            Ended,  ///< The program is over; see @ref exitCode.
            Failed  ///< The debugger did not start or ended; see @ref problem.
        };
        enum class Reason { Breakpoint, Step, Pause, Exception, Signal, Other };

        DebugAdapter() = default;
        ~DebugAdapter() { stop(); }
        DebugAdapter(const DebugAdapter&) = delete;
        DebugAdapter& operator=(const DebugAdapter&) = delete;

        /**
         * @brief Runs @p program under the first of @p debuggers that works.
         *
         * One that does not understand the protocol ends at once, and the next is tried. False, with
         * @ref problem set, when there is none.
         */
        bool start(std::vector<std::vector<std::string>> debuggers, DebugProgram program, const Breakpoints& breakpoints);
        /** @brief Ends the program and the debugger. */
        void stop();
        void poll();

        [[nodiscard]] State state() const { return state_; }
        /** @brief Whether a program is being debugged. */
        [[nodiscard]] bool isActive() const { return state_ == State::Starting || state_ == State::Running || state_ == State::Halted; }
        [[nodiscard]] bool isHalted() const { return state_ == State::Halted; }
        [[nodiscard]] const std::string& problem() const { return problem_; }
        /** @brief Changes when anything here does. */
        [[nodiscard]] std::uint64_t revision() const { return revision_; }

        // Each does nothing unless the program is in the state for it.
        void resume() { go("continue"); }
        void stepOver() { go("next"); }
        void stepInto() { go("stepIn"); }
        void stepOut() { go("stepOut"); }
        void pause();

        /** @brief Tells a debugger that runs what changed; without one, nothing. */
        void setBreakpoints(const Breakpoints& breakpoints);
        /** @brief Whether the program has code at that breakpoint. True as long as it is not known. */
        [[nodiscard]] bool isReachable(const std::string& path, std::size_t line) const;
        void setStopAtExceptions(bool stop);

        // While it is halted:
        /** @brief Another number each time it halts. */
        [[nodiscard]] std::uint64_t halt() const { return halt_; }
        [[nodiscard]] Reason reason() const { return reason_; }
        /** @brief Such as "SIGSEGV", or what the debugger says of the exception. */
        [[nodiscard]] const std::string& detail() const { return detail_; }
        /** @brief Empty until the debugger has told them. */
        [[nodiscard]] const std::vector<DebugFrame>& frames() const { return frames_; }

        /** @brief Answers are dropped once the program goes on. */
        using Variables = std::function<void(const std::vector<DebugVariable>&)>;
        /** @brief The arguments and local variables of a call. */
        void locals(std::int64_t frame, Variables answer);
        void variables(std::int64_t parts, Variables answer);
        /** @param quiet For a name under the pointer: nothing that changes the program is evaluated on purpose. */
        void evaluate(const std::string& expression, std::int64_t frame, bool quiet, std::function<void(bool, const DebugVariable&)> answer);

        // Once it has ended:
        [[nodiscard]] int exitCode() const { return exitCode_; }
        /** @brief The signal that ended it, such as "SIGABRT", or an empty string. */
        [[nodiscard]] const std::string& endedBy() const { return endedBy_; }

        /** @brief What the program and the debugger print, in the pieces it comes in. */
        std::function<void(const std::string& text)> onOutput;

    private:
        using Handler = std::function<void(bool, const JsonValue&)>;

        void next();
        void launch(bool quoted = false);
        void sendAll();
        void request(const std::string& command, JsonValue arguments, Handler handler = {});
        void whileHalted(const std::string& command, JsonValue arguments, Handler handler);
        void received(const JsonValue& message);
        void event(const std::string& name, const JsonValue& body);
        void halted(const JsonValue& body);
        void askFrames();
        void sendBreakpoints(const std::string& path);
        void sendExceptions();
        /** @brief Halts the program for as long as it takes to tell the debugger something; nobody sees it. */
        void interrupt();
        void sendLater();
        /** @brief The debugger has said that the program goes on; gone() follows when it does. */
        void going();
        void gone();
        void noteBreakpoint(const JsonValue& breakpoint);
        void go(const char* command);
        void fail(std::string why);

        struct Sent { std::string path; std::size_t line = 0; bool reachable = true; };

        ToolProcess process_;
        LspFraming framing_;
        State state_ = State::Idle;
        std::string problem_;
        std::uint64_t revision_ = 1;
        std::vector<std::vector<std::string>> debuggers_;
        DebugProgram program_;
        std::map<std::string, Breakpoints::Lines> wanted_;
        std::map<std::int64_t, Sent> known_;  ///< By the debugger's number.
        bool configured_ = false, launched_ = false, pausing_ = false, stopAtExceptions_ = false;
        bool going_ = false;           ///< Told to go on, and not known to run yet.
        std::set<std::string> later_;  ///< Files whose breakpoints wait for a halt.
        bool exceptionsLater_ = false;
        bool pauseLater_ = false;
        bool gdb_ = false;             ///< And not LLDB.
        std::optional<std::chrono::steady_clock::time_point> goneAt_;  ///< From when on to look whether it runs.
        std::chrono::steady_clock::time_point interruptAt_;  ///< Not before.
        bool interrupting_ = false;    ///< The pause that was asked for is not the user's.
        std::chrono::steady_clock::time_point launchedAt_;
        std::string exceptionFilter_;
        std::int64_t exceptionBreakpoint_ = -1;
        std::int64_t lastId_ = 0, thread_ = 0, pid_ = 0;
        std::uint64_t halt_ = 0;  ///< Which halt it is, to know late answers by.
        std::map<std::int64_t, Handler> pending_;
        Reason reason_ = Reason::Other;
        std::string detail_, endedBy_;
        std::vector<DebugFrame> frames_;
        int exitCode_ = 0;
    };
}
