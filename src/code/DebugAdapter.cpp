// SPDX-License-Identifier: MS-PL
#include "CNA/Studio/Code/DebugAdapter.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <utility>

#if !defined(_WIN32)
#    include <csignal>
#    include <sys/types.h>
#endif

namespace CNA::Studio
{
    namespace
    {
        constexpr std::chrono::seconds kPatience{20};

        JsonValue object(std::initializer_list<std::pair<const char*, JsonValue>> members)
        {
            JsonValue value = JsonValue::makeObject();
            for (const auto& [name, member] : members) { value.set(name, member); }
            return value;
        }

        std::int64_t integer(const JsonValue& value) { return static_cast<std::int64_t>(value.asNumber()); }

        std::string signalName(int number)
        {
#if !defined(_WIN32)
            switch (number)
            {
                case SIGSEGV: return "SIGSEGV";
                case SIGABRT: return "SIGABRT";
                case SIGFPE: return "SIGFPE";
                case SIGILL: return "SIGILL";
                case SIGBUS: return "SIGBUS";
                case SIGTRAP: return "SIGTRAP";
                default: break;
            }
#endif
            return number > 0 ? "signal " + std::to_string(number) : std::string{};
        }

        /** @brief Signals a program does not outlive unless it says so. */
        bool isFatal(const std::string& signal)
        {
            return signal == "SIGSEGV" || signal == "SIGABRT" || signal == "SIGFPE" || signal == "SIGILL" || signal == "SIGBUS";
        }

        DebugVariable variableOf(const JsonValue& item, const char* value)
        {
            DebugVariable variable{item["name"].asString(), item[value].asString(), item["type"].asString(), integer(item["variablesReference"])};
            if (variable.value.empty() && variable.parts != 0) { variable.value = "{" + variable.type + "}"; }
            return variable;
        }
    }

    std::vector<std::vector<std::string>> findDebuggers()
    {
        std::vector<std::vector<std::string>> found;
        // GDB first: it reads what GCC writes, which is what builds games on Linux unless told otherwise.
        // Without debuginfod, which would fetch the system's libraries' symbols from the internet.
        if (const std::string gdb = findTool({"gdb"}); !gdb.empty()) { found.push_back({gdb, "-q", "-iex", "set debuginfod enabled off", "-i=dap"}); }
        if (const std::string lldb = findTool({"lldb-dap", "lldb-dap-22", "lldb-dap-21", "lldb-dap-20", "lldb-dap-19", "lldb-dap-18", "lldb-vscode", "lldb-vscode-17"}); !lldb.empty()) { found.push_back({lldb}); }
        return found;
    }

    bool DebugAdapter::start(std::vector<std::vector<std::string>> debuggers, DebugProgram program, const Breakpoints& breakpoints)
    {
        stop();
        debuggers_ = std::move(debuggers);
        program_ = std::move(program);
        wanted_ = breakpoints.files();
        problem_ = "No debugger was found. Install GDB 14 or newer, or LLDB with lldb-dap.";
        // GDB would say that it started it.
        std::error_code code;
        if (!std::filesystem::is_regular_file(program_.executable, code)) { fail("There is no program '" + program_.executable + "'."); return false; }
        next();
        return state_ == State::Starting;
    }

    void DebugAdapter::next()
    {
        process_.end();
        framing_ = {};
        pending_.clear();
        known_.clear();
        frames_.clear();
        detail_.clear();
        endedBy_.clear();
        exceptionFilter_.clear();
        configured_ = launched_ = pausing_ = going_ = exceptionsLater_ = interrupting_ = false;
        later_.clear();
        exceptionBreakpoint_ = -1;
        thread_ = pid_ = 0;
        exitCode_ = 0;
        ++halt_;
        ++revision_;
        while (!debuggers_.empty())
        {
            const std::vector<std::string> command = debuggers_.front();
            debuggers_.erase(debuggers_.begin());
            if (const std::string why = process_.start(command, program_.directory); !why.empty()) { problem_ = command.front() + ": " + why; continue; }
            state_ = State::Starting;
            problem_ = command.front() + " ended before the program ran. GDB has to be version 14 or newer, with Python.";
            request("initialize", object({{"clientID", "cna-studio"}, {"adapterID", "cna-studio"}, {"pathFormat", "path"}, {"linesStartAt1", true},
                                          {"columnsStartAt1", true}, {"supportsVariableType", true}}),
                    [this](bool succeeded, const JsonValue& answer) {
                        if (!succeeded) { fail("The debugger refused to start: " + answer["message"].asString()); return; }
                        for (const JsonValue& filter : answer["body"]["exceptionBreakpointFilters"].getElements())
                        {
                            const std::string name = filter["filter"].asString();
                            if (name == "throw" || name == "cpp_throw") { exceptionFilter_ = name; }
                        }
                        JsonValue::Array arguments;
                        for (const std::string& argument : program_.arguments) { arguments.emplace_back(argument); }
                        request("launch", object({{"program", program_.executable}, {"args", JsonValue{std::move(arguments)}}, {"cwd", program_.directory}}),
                                [this](bool started, const JsonValue& result) {
                                    if (!started) { fail("The debugger could not start the game: " + result["message"].asString("no reason given")); return; }
                                    launched_ = true;
                                    launchedAt_ = std::chrono::steady_clock::now();
                                    if (state_ == State::Starting && configured_) { state_ = State::Running; ++revision_; }
                                });
                    });
            return;
        }
        state_ = State::Failed;
    }

    void DebugAdapter::stop()
    {
#if !defined(_WIN32)
        // The debugger is its parent and has not collected it, so the number is still the program's.
        if (isActive() && pid_ > 0) { ::kill(static_cast<pid_t>(pid_), SIGKILL); }
#endif
        process_.end();
        pending_.clear();
        frames_.clear();
        ++halt_;
        if (state_ != State::Idle) { ++revision_; }
        state_ = State::Idle;
    }

    void DebugAdapter::fail(std::string why)
    {
        stop();
        problem_ = std::move(why);
        state_ = State::Failed;
    }

    void DebugAdapter::poll()
    {
        if (!isActive()) { return; }
        std::string arrived;
        std::string why = process_.read(arrived);
        for (const std::string& body : framing_.feed(arrived))
        {
            if (const JsonParseResult parsed = Json::parse(body); parsed.succeeded) { received(parsed.value); }
            if (!isActive()) { return; }
        }
        // Where a process may not be traced, GDB says nothing at all.
        if (launched_ && configured_ && pid_ == 0 && std::chrono::steady_clock::now() - launchedAt_ > kPatience) { fail("The debugger could not start the game. The system may not allow it to."); return; }
        if (why.empty()) { why = process_.flush(); }
        if (why.empty()) { return; }
        if (state_ == State::Starting && !launched_) { next(); }
        else { fail("The debugger ended."); }
    }

    void DebugAdapter::request(const std::string& command, JsonValue arguments, Handler handler)
    {
        const std::int64_t id = ++lastId_;
        if (handler) { pending_[id] = std::move(handler); }
        process_.send(LspFraming::frame(Json::write(object({{"seq", id}, {"type", "request"}, {"command", command}, {"arguments", std::move(arguments)}}), false)));
    }

    void DebugAdapter::whileHalted(const std::string& command, JsonValue arguments, Handler handler)
    {
        if (state_ != State::Halted) { return; }
        request(command, std::move(arguments), [this, now = halt_, handler = std::move(handler)](bool succeeded, const JsonValue& answer) {
            if (now == halt_) { handler(succeeded, answer); }
        });
    }

    void DebugAdapter::received(const JsonValue& message)
    {
        const std::string type = message["type"].asString();
        if (type == "event") { event(message["event"].asString(), message["body"]); return; }
        if (type != "response") { return; }
        const auto found = pending_.find(integer(message["request_seq"]));
        if (found == pending_.end()) { return; }
        const Handler handler = std::move(found->second);
        pending_.erase(found);
        handler(message["success"].asBoolean(false), message);
    }

    void DebugAdapter::event(const std::string& name, const JsonValue& body)
    {
        if (name == "initialized")
        {
            for (const auto& [path, lines] : wanted_) { sendBreakpoints(path); }
            sendExceptions();
            request("configurationDone", JsonValue::makeObject());
            configured_ = true;
            if (launched_) { state_ = State::Running; ++revision_; }
        }
        else if (name == "process") { pid_ = integer(body["systemProcessId"]); }
        else if (name == "output")
        {
            if (onOutput && body["category"].asString() != "telemetry") { onOutput(body["output"].asString()); }
        }
        else if (name == "breakpoint") { noteBreakpoint(body["breakpoint"]); }
        else if (name == "stopped") { halted(body); }
        else if (name == "continued")
        {
            if (state_ == State::Halted) { state_ = State::Running; frames_.clear(); ++halt_; ++revision_; }
        }
        else if (name == "exited" || name == "terminated")
        {
            // GDB gives 0 for a program that a signal ended, so what it last halted at tells.
            if (name == "exited") { exitCode_ = static_cast<int>(integer(body["exitCode"])); }
            if (endedBy_.empty() && reason_ == Reason::Signal && isFatal(detail_)) { endedBy_ = detail_; }
            pid_ = 0;
            const std::string ending = endedBy_;
            stop();
            endedBy_ = ending;
            state_ = State::Ended;
        }
    }

    void DebugAdapter::halted(const JsonValue& body)
    {
        state_ = State::Halted;
        ++halt_;
        frames_.clear();
        detail_.clear();
        thread_ = integer(body["threadId"]);
        const std::string reason = body["reason"].asString();
        const std::string text = body["text"].asString(body["description"].asString());
        const JsonValue::Array& hit = body["hitBreakpointIds"].getElements();
        const bool pausing = std::exchange(pausing_, false), interrupting = std::exchange(interrupting_, false);
        if (std::any_of(hit.begin(), hit.end(), [this](const JsonValue& id) { return integer(id) == exceptionBreakpoint_; })) { reason_ = Reason::Exception; }
        else if (reason.ends_with("breakpoint")) { reason_ = Reason::Breakpoint; }
        else if (reason == "step") { reason_ = Reason::Step; }
        else if (pausing || reason == "pause") { reason_ = Reason::Pause; }
        else if (reason == "signal" || text.starts_with("signal ")) { reason_ = Reason::Signal; }
        else if (reason == "exception") { reason_ = Reason::Exception; detail_ = text; }
        else { reason_ = Reason::Other; }

        sendLater();
        if (interrupting && reason_ == Reason::Pause) { go("continue"); return; }

        if (reason_ == Reason::Signal && text.starts_with("signal ")) { detail_ = text.substr(7, text.find_first_of(": ", 7) - 7); }
        if (reason_ == Reason::Signal && detail_.empty())
        {
            // GDB does not say which, but knows it.
            whileHalted("evaluate", object({{"expression", "$_siginfo.si_signo"}, {"context", "watch"}}), [this](bool succeeded, const JsonValue& answer) {
                if (succeeded) { detail_ = signalName(std::atoi(answer["body"]["result"].asString().c_str())); }
                askFrames();
            });
            return;
        }
        askFrames();
    }

    void DebugAdapter::askFrames()
    {
        whileHalted("stackTrace", object({{"threadId", thread_}, {"startFrame", 0}, {"levels", 200}}), [this](bool succeeded, const JsonValue& answer) {
            if (!succeeded) { return; }
            for (const JsonValue& item : answer["body"]["stackFrames"].getElements())
            {
                const std::int64_t line = integer(item["line"]);
                DebugFrame frame{integer(item["id"]), item["name"].asString("?"), item["source"]["path"].asString(), line > 0 ? static_cast<std::size_t>(line - 1) : 0};
                frames_.push_back(std::move(frame));
            }
            ++revision_;
        });
        ++revision_;
    }

    void DebugAdapter::go(const char* command)
    {
        if (state_ != State::Halted) { return; }
        state_ = State::Running;
        frames_.clear();
        ++halt_;
        ++revision_;
        going_ = true;
        request(command, object({{"threadId", thread_}}), [this](bool succeeded, const JsonValue& answer) {
            going_ = false;
            sendLater();
            if (!succeeded && onOutput) { onOutput("The debugger: " + answer["message"].asString("it did not go on") + "\n"); }
        });
    }

    void DebugAdapter::sendLater()
    {
        for (const std::string& path : std::exchange(later_, {})) { sendBreakpoints(path); }
        if (std::exchange(exceptionsLater_, false)) { sendExceptions(); }
    }

    void DebugAdapter::interrupt()
    {
        if (state_ == State::Halted) { sendLater(); return; }
        if (state_ != State::Running || going_ || pausing_) { return; }  // Then one of these sends it.
        pause();
        interrupting_ = true;
    }

    void DebugAdapter::pause()
    {
        interrupting_ = false;
        if (state_ != State::Running || pausing_) { return; }
        pausing_ = true;
        // LLDB wants a thread, and the first has the program's number there; GDB numbers them from 1.
        request("threads", JsonValue::makeObject(), [this](bool, const JsonValue& answer) {
            if (state_ != State::Running) { return; }
            const JsonValue::Array& threads = answer["body"]["threads"].getElements();
            request("pause", object({{"threadId", threads.empty() ? JsonValue{1} : threads.front()["id"]}}), [this](bool succeeded, const JsonValue&) { if (!succeeded) { pausing_ = interrupting_ = false; } });
        });
    }

    void DebugAdapter::setBreakpoints(const Breakpoints& breakpoints)
    {
        const std::map<std::string, Breakpoints::Lines> before = std::exchange(wanted_, breakpoints.files());
        if (!isActive() || !configured_) { return; }
        for (const auto& [path, lines] : before) { if (!wanted_.contains(path)) { sendBreakpoints(path); } }
        for (const auto& [path, lines] : wanted_)
        {
            if (const auto old = before.find(path); old == before.end() || old->second != lines) { sendBreakpoints(path); }
        }
    }

    void DebugAdapter::sendBreakpoints(const std::string& path)
    {
        // GDB 16 never answers when they come while it sets the program going, and never stops there.
        if (going_) { later_.insert(path); return; }
        const auto found = wanted_.find(path);
        const Breakpoints::Lines lines = found != wanted_.end() ? found->second : Breakpoints::Lines{};
        std::erase_if(known_, [&](const auto& entry) { return entry.second.path == path; });
        JsonValue::Array places;
        for (const std::size_t line : lines) { places.push_back(object({{"line", static_cast<std::int64_t>(line + 1)}})); }
        request("setBreakpoints", object({{"source", object({{"path", path}})}, {"breakpoints", JsonValue{std::move(places)}}}),
                [this, path, lines](bool succeeded, const JsonValue& answer) {
                    // GDB before 16 takes them only while the program is halted.
                    if (!succeeded && answer["message"].asString() == "notStopped") { later_.insert(path); interrupt(); }
                    if (!succeeded) { return; }
                    auto line = lines.begin();
                    for (const JsonValue& breakpoint : answer["body"]["breakpoints"].getElements())
                    {
                        if (line == lines.end()) { break; }
                        known_[integer(breakpoint["id"])] = {path, *line++, true};
                        noteBreakpoint(breakpoint);
                    }
                });
    }

    void DebugAdapter::noteBreakpoint(const JsonValue& breakpoint)
    {
        const auto found = known_.find(integer(breakpoint["id"]));
        if (found == known_.end()) { return; }
        const bool reachable = breakpoint["verified"].asBoolean(false);
        if (found->second.reachable != reachable) { found->second.reachable = reachable; ++revision_; }
    }

    bool DebugAdapter::isReachable(const std::string& path, std::size_t line) const
    {
        if (state_ != State::Running && state_ != State::Halted) { return true; }
        return std::none_of(known_.begin(), known_.end(), [&](const auto& entry) { return !entry.second.reachable && entry.second.line == line && entry.second.path == path; });
    }

    void DebugAdapter::setStopAtExceptions(bool stop)
    {
        if (stopAtExceptions_ == stop) { return; }
        stopAtExceptions_ = stop;
        if (isActive() && configured_) { sendExceptions(); }
    }

    void DebugAdapter::sendExceptions()
    {
        exceptionBreakpoint_ = -1;
        if (exceptionFilter_.empty()) { return; }
        JsonValue::Array filters;
        if (stopAtExceptions_) { filters.emplace_back(exceptionFilter_); }
        request("setExceptionBreakpoints", object({{"filters", JsonValue{std::move(filters)}}}), [this](bool succeeded, const JsonValue& answer) {
            if (!succeeded && answer["message"].asString() == "notStopped") { exceptionsLater_ = true; interrupt(); return; }
            const JsonValue::Array& made = answer["body"]["breakpoints"].getElements();
            if (stopAtExceptions_ && !made.empty() && made.front()["id"].getType() == JsonType::Number) { exceptionBreakpoint_ = integer(made.front()["id"]); }
        });
    }

    void DebugAdapter::locals(std::int64_t frame, Variables answer)
    {
        whileHalted("scopes", object({{"frameId", frame}}), [this, answer = std::move(answer)](bool, const JsonValue& result) {
            // The scopes come one by one, but are shown at once and in their order.
            struct Gathered { std::vector<std::vector<DebugVariable>> scopes; std::size_t missing = 0; };
            auto gathered = std::make_shared<Gathered>();
            std::vector<std::int64_t> wanted;
            for (const JsonValue& scope : result["body"]["scopes"].getElements())
            {
                const std::string name = scope["name"].asString();
                if (name == "Registers" || name.starts_with("Global") || scope["expensive"].asBoolean(false)) { continue; }
                wanted.push_back(integer(scope["variablesReference"]));
            }
            gathered->scopes.resize(wanted.size());
            gathered->missing = wanted.size();
            if (wanted.empty()) { answer({}); return; }
            for (std::size_t i = 0; i < wanted.size(); ++i)
            {
                variables(wanted[i], [gathered, i, answer](const std::vector<DebugVariable>& found) {
                    gathered->scopes[i] = found;
                    if (--gathered->missing > 0) { return; }
                    std::vector<DebugVariable> all;
                    for (const auto& scope : gathered->scopes) { all.insert(all.end(), scope.begin(), scope.end()); }
                    answer(all);
                });
            }
        });
    }

    void DebugAdapter::variables(std::int64_t parts, Variables answer)
    {
        whileHalted("variables", object({{"variablesReference", parts}}), [answer = std::move(answer)](bool, const JsonValue& result) {
            std::vector<DebugVariable> found;
            for (const JsonValue& item : result["body"]["variables"].getElements()) { found.push_back(variableOf(item, "value")); }
            answer(found);
        });
    }

    void DebugAdapter::evaluate(const std::string& expression, std::int64_t frame, bool quiet, std::function<void(bool, const DebugVariable&)> answer)
    {
        whileHalted("evaluate", object({{"expression", expression}, {"frameId", frame}, {"context", quiet ? "hover" : "watch"}}),
                    [expression, answer = std::move(answer)](bool succeeded, const JsonValue& result) {
                        DebugVariable variable = succeeded ? variableOf(result["body"], "result") : DebugVariable{{}, result["message"].asString(result["body"]["error"]["format"].asString("cannot be evaluated")), {}, 0};
                        variable.name = expression;
                        answer(succeeded, variable);
                    });
    }
}
