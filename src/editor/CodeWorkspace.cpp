// SPDX-License-Identifier: MS-PL
#include "CNA/Studio/Editor/CodeWorkspace.hpp"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <iterator>
#include <tuple>

#include "CNA/Studio/Core/StudioFileWrite.hpp"
#include "CNA/Studio/Editor/EditorSession.hpp"
#include "CNA/Studio/Project/LanguageAdapter.hpp"

namespace fs = std::filesystem;

namespace CNA::Studio::Editor
{
    namespace
    {
        /** @brief Larger ones are not source code, whatever their name says. */
        constexpr std::uintmax_t kLargestFile = 32u << 20;

        std::optional<std::string> readFile(const fs::path& path)
        {
            std::ifstream stream{path, std::ios::binary};
            if (!stream) { return std::nullopt; }
            return std::string{std::istreambuf_iterator<char>{stream}, {}};
        }

        int rankOf(const fs::path& path)
        {
            const std::string extension = path.extension().string();
            for (const char* cpp : {".cpp", ".cc", ".cxx", ".hpp", ".h", ".hh", ".hxx", ".inl"}) { if (extension == cpp) { return 0; } }
            for (const char* text : {".txt", ".cmake", ".md", ".json", ".fx", ".glsl", ".hlsl"}) { if (extension == text) { return 1; } }
            return path.filename() == ".clang-format" || path.filename() == ".gitignore" ? 1 : -1;
        }

        bool isCpp(const std::string& path) { return rankOf(path) == 0; }
    }

    CodeWorkspace::CodeWorkspace(EditorSession& session) : session_(session)
    {
        server_.onDiagnostics([this](const std::string& path, const std::vector<CodeDiagnostic>& problems) {
            if (CodeFile* file = find(path)) { file->problems = problems; ++revision_; }
        });
    }

    CodeWorkspace::~CodeWorkspace() { keepBreakpoints(); }

    fs::path CodeWorkspace::root() const { return session_.studio().hasProject() ? fs::path{session_.studio().getProject().getRootPath()} : fs::path{}; }

    CodeFile* CodeWorkspace::find(const std::string& absolute) const
    {
        for (const auto& file : files_) { if (file->path == absolute) { return file.get(); } }
        return nullptr;
    }

    std::vector<std::string> CodeWorkspace::projectFiles() const
    {
        std::vector<std::string> found;
        const fs::path top = root();
        if (top.empty()) { return found; }
        std::error_code code;
        for (fs::recursive_directory_iterator it{top, fs::directory_options::skip_permission_denied, code}, end; !code && it != end; it.increment(code))
        {
            const std::string name = it->path().filename().string();
            if (it->is_directory(code))
            {
                // What builds leave behind is not the user's.
                if (name.starts_with(".") || name == "build" || name.starts_with("build-") || name == "cna-generated") { it.disable_recursion_pending(); }
            }
            else if (rankOf(it->path()) >= 0) { found.push_back(it->path().lexically_relative(top).generic_string()); }
        }
        std::sort(found.begin(), found.end(), [](const std::string& a, const std::string& b) {
            const auto key = [](const std::string& name) { return std::tuple{name.starts_with("Source/") ? 0 : 1, rankOf(name), std::string_view{name}}; };
            return key(a) < key(b);
        });
        return found;
    }

    CodeFile* CodeWorkspace::open(const std::string& path, const std::optional<TextPosition>& at, std::string* problem)
    {
        projectChanged();
        const fs::path top = root();
        const fs::path absolute = (fs::path{path}.is_absolute() ? fs::path{path} : top / path).lexically_normal();
        CodeFile* file = find(absolute.string());
        if (file == nullptr)
        {
            const auto fail = [&](const std::string& why) -> CodeFile* {
                if (problem != nullptr) { *problem = why; }
                session_.studio().log(LogSeverity::Error, why);
                return nullptr;
            };
            std::error_code code;
            if (!fs::is_regular_file(absolute, code)) { return fail("There is no file '" + absolute.string() + "'."); }
            if (fs::file_size(absolute, code) > kLargestFile) { return fail("'" + absolute.string() + "' is too large to edit."); }
            const std::optional<std::string> bytes = readFile(absolute);
            auto made = std::make_unique<CodeFile>(absolute.string());
            if (!bytes || !made->text.load(*bytes)) { return fail("'" + absolute.string() + "' " + (bytes ? "is not UTF-8 text." : "cannot be read.")); }
            made->written_ = fs::last_write_time(absolute, code);
            const fs::path inside = top.empty() ? fs::path{} : absolute.lexically_relative(top.lexically_normal());
            const bool own = !inside.empty() && *inside.begin() != "..";
            made->name = own ? inside.generic_string() : absolute.filename().string();
            made->readOnly = !own;
            file = files_.emplace_back(std::move(made)).get();
            file->text.addListener([this, file](const TextChange& change) { session_.game().breakpoints().edited(file->path, change); });
            if (isCpp(file->path) && server_.state() != LanguageServer::State::Stopped) { server_.open(file->path, file->text); }
        }
        if (at) { file->cursor.place(*at); }
        activate(file);
        return file;
    }

    void CodeWorkspace::activate(CodeFile* file)
    {
        active_ = file;
        ++revision_;
    }

    void CodeWorkspace::close(CodeFile* file)
    {
        const auto at = std::find_if(files_.begin(), files_.end(), [&](const auto& one) { return one.get() == file; });
        if (at == files_.end()) { return; }
        server_.close(file->path);
        const auto index = static_cast<std::size_t>(at - files_.begin());
        const bool shown = file == active_;
        files_.erase(at);
        if (shown) { active_ = files_.empty() ? nullptr : files_[std::min(index, files_.size() - 1)].get(); }
        ++revision_;
    }

    std::string CodeWorkspace::save(CodeFile& file)
    {
        if (file.readOnly) { return file.name + " is not part of the project."; }
        const StudioFileWriteResult result = studioWriteFileAtomically(fs::path{file.path}, file.text.bytes());
        if (!result.succeeded) { return "'" + file.name + "' could not be saved: " + result.error; }
        std::error_code code;
        file.written_ = fs::last_write_time(file.path, code);
        file.changedOutside = false;
        file.text.markSaved();
        server_.saved(file.path);
        ++revision_;
        return {};
    }

    std::string CodeWorkspace::saveAll()
    {
        for (const auto& file : files_)
        {
            if (!file->text.isModified()) { continue; }
            if (std::string problem = save(*file); !problem.empty()) { return problem; }
        }
        return {};
    }

    bool CodeWorkspace::isModified() const
    {
        return std::any_of(files_.begin(), files_.end(), [](const auto& file) { return file->text.isModified(); });
    }

    void CodeWorkspace::projectChanged()
    {
        const std::string now = root().string();
        if (now == project_) { return; }
        server_.stop();
        files_.clear();
        trail_.clear();
        active_ = nullptr;
        compileCommands_.clear();
        keepBreakpoints();
        project_ = now;
        readBreakpoints();
        ++revision_;
    }

    void CodeWorkspace::startServer()
    {
        const StudioContext& studio = session_.studio();
        if (!studio.hasProject() || studio.getLanguage() == nullptr) { return; }
        const std::string commands = studio.getLanguage()->newestBuiltGame(studio.getProject()).compileCommandsDirectory;
        // Without them clangd would not find the engine and would call every line of the game wrong.
        if (commands.empty()) { return; }
        std::error_code code;
        const auto written = fs::last_write_time(fs::path{commands} / "compile_commands.json", code);
        const bool same = commands == compileCommands_ && written == commandsWritten_;
        if (same && server_.state() != LanguageServer::State::Stopped) { return; }
        const std::string executable = serverExecutable.empty() ? findLanguageServer() : serverExecutable == "-" ? std::string{} : serverExecutable;
        if (executable.empty()) { return; }
        server_.stop();
        compileCommands_ = commands;
        commandsWritten_ = written;
        if (server_.start(executable, root().string(), commands))
        {
            for (const auto& file : files_) { if (isCpp(file->path)) { server_.open(file->path, file->text); } }
        }
    }

    void CodeWorkspace::lookOutside()
    {
        for (const auto& file : files_)
        {
            std::error_code code;
            const auto written = fs::last_write_time(file->path, code);
            if (code || written == file->written_) { continue; }
            file->written_ = written;
            const std::optional<std::string> bytes = readFile(file->path);
            if (!bytes || *bytes == file->text.bytes()) { continue; }
            if (file->text.isModified()) { file->changedOutside = true; ++revision_; continue; }
            // Through an edit rather than a load, so that undo still leads back and clangd hears of it.
            TextDocument read;
            if (!read.load(*bytes)) { continue; }
            const TextPosition caret = file->cursor.caret();
            // All of the text is replaced, which would take the breakpoints with it.
            Breakpoints::Lines lines = session_.game().breakpoints().in(file->path);
            (void)file->text.replace({{}, file->text.end()}, read.text({{}, read.end()}));
            if (file->text.bytes() == *bytes) { file->text.markSaved(); }
            file->cursor.place(caret);
            std::erase_if(lines, [&](std::size_t line) { return line >= file->text.lineCount(); });
            session_.game().breakpoints().set(file->path, std::move(lines));
            ++revision_;
        }
    }

    void CodeWorkspace::poll()
    {
        projectChanged();
        server_.poll();
        const auto now = std::chrono::steady_clock::now();
        if (now < nextLook_) { return; }
        nextLook_ = now + std::chrono::seconds{1};
        lookOutside();
        keepBreakpoints();
        // A build writes the commands anew, and may be half way through.
        if (!files_.empty() && session_.game().state() != GameWorkflow::State::Building) { startServer(); }
    }

    std::string CodeWorkspace::help() const
    {
        if (server_.state() == LanguageServer::State::Ready) { return {}; }
        if (server_.state() == LanguageServer::State::Starting) { return "Reading the code\u2026"; }
        if (server_.state() == LanguageServer::State::Failed) { return "No completion: " + server_.problem(); }
        const bool none = serverExecutable == "-" || (serverExecutable.empty() && findLanguageServer().empty());
        return none ? "No completion: clangd is not installed." : "Completion and checking start after the first build.";
    }

    void CodeWorkspace::complete(std::function<void(std::vector<CodeCompletion>)> answer)
    {
        if (active_ == nullptr || server_.state() != LanguageServer::State::Ready) { return; }
        server_.complete(active_->path, active_->cursor.caret(), std::move(answer));
    }

    void CodeWorkspace::describe(const TextPosition& at, std::function<void(std::string)> answer)
    {
        if (active_ == nullptr) { return; }
        DebugAdapter& debugger = session_.game().debugger();
        if (const std::string expression = studioExpressionAt(active_->text, at); debugger.isHalted() && !expression.empty())
        {
            // What is no variable there may still be something clangd knows.
            debugger.evaluate(expression, haltedFrame_, true, [this, path = active_->path, at, answer](bool known, const DebugVariable& value) {
                if (known) { answer(value.name + " = " + value.value + (value.type.empty() ? "" : "\n" + value.type)); }
                else if (server_.state() == LanguageServer::State::Ready) { server_.hover(path, at, answer); }
            });
            return;
        }
        if (server_.state() != LanguageServer::State::Ready) { return; }
        server_.hover(active_->path, at, std::move(answer));
    }

    std::string studioExpressionAt(const TextDocument& text, const TextPosition& at)
    {
        const TextRange word = text.wordAt(at);
        const std::string& line = text.line(word.start.line);
        if (word.isEmpty() || (line[word.start.byte] >= '0' && line[word.start.byte] <= '9')) { return {}; }
        std::size_t first = word.start.byte;
        while (true)
        {
            const std::string_view before = std::string_view{line}.substr(0, first);
            const std::size_t sign = before.ends_with(".") ? 1 : before.ends_with("->") || before.ends_with("::") ? 2 : 0;
            if (sign == 0 || first == sign) { break; }
            const TextRange owner = text.wordAt({word.start.line, first - sign});
            // The result of a call is not looked for: calling it again could change the game.
            if (owner.isEmpty() || owner.end.byte != first - sign) { return {}; }
            first = owner.start.byte;
        }
        return line.substr(first, word.end.byte - first);
    }

    void CodeWorkspace::toggleBreakpoint()
    {
        if (active_ != nullptr && isCpp(active_->path)) { session_.game().breakpoints().toggle(active_->path, active_->cursor.caret().line); }
    }

    const Breakpoints::Lines& CodeWorkspace::breakpointsIn(const CodeFile& file) const { return session_.game().breakpoints().in(file.path); }
    bool CodeWorkspace::isReachable(const CodeFile& file, std::size_t line) const { return session_.game().debugger().isReachable(file.path, line); }
    // Each only grows.
    std::uint64_t CodeWorkspace::breakpointRevision() const { return haltedRevision_ + session_.game().breakpoints().revision() + session_.game().debugger().revision(); }

    void CodeWorkspace::setHaltedAt(const std::string& path, std::size_t line, std::int64_t frame)
    {
        halted_ = {path.empty() ? path : fs::path{path}.lexically_normal().string(), {line, 0}};
        haltedFrame_ = frame;
        ++haltedRevision_;
    }

    std::optional<std::size_t> CodeWorkspace::haltedAt(const CodeFile& file) const
    {
        return !halted_.path.empty() && halted_.path == file.path ? std::optional{halted_.at.line} : std::nullopt;
    }

    void CodeWorkspace::readBreakpoints()
    {
        const std::optional<std::string> bytes = breakpointFile.empty() ? std::nullopt : readFile(breakpointFile);
        const JsonParseResult parsed = bytes ? Json::parse(*bytes) : JsonParseResult{};
        session_.game().breakpoints().fromJson(parsed.succeeded ? parsed.value["projects"][project_] : JsonValue{}, project_);
        breakpointsKept_ = session_.game().breakpoints().revision();
    }

    void CodeWorkspace::keepBreakpoints()
    {
        const Breakpoints& breakpoints = session_.game().breakpoints();
        if (breakpointFile.empty() || project_.empty() || breakpointsKept_ == breakpoints.revision()) { return; }
        breakpointsKept_ = breakpoints.revision();
        // Read anew: another window of Studio may have written those of its project.
        const std::optional<std::string> bytes = readFile(breakpointFile);
        const JsonParseResult parsed = bytes ? Json::parse(*bytes) : JsonParseResult{};
        JsonValue projects = parsed.succeeded && parsed.value["projects"].isObject() ? parsed.value["projects"] : JsonValue::makeObject();
        projects.set(project_, breakpoints.toJson(project_));
        JsonValue all = JsonValue::makeObject();
        all.set("projects", std::move(projects));
        // Without them nothing is lost that could not be set again, so a failure is no more than a line in the log.
        std::error_code code;
        fs::create_directories(fs::path{breakpointFile}.parent_path(), code);
        if (const auto result = studioWriteFileAtomically(fs::path{breakpointFile}, Json::write(all, true)); !result.succeeded) { session_.studio().log(LogSeverity::Warning, "The breakpoints were not kept: " + result.error); }
    }

    void CodeWorkspace::goToDefinition(const TextPosition& at)
    {
        if (active_ == nullptr || server_.state() != LanguageServer::State::Ready) { return; }
        const Place from{active_->path, at};
        server_.definition(from.path, at, [this, from](const std::vector<CodeLocation>& found) {
            if (found.empty()) { session_.studio().log(LogSeverity::Info, "No definition is known for this."); return; }
            CodeFile* file = open(found.front().path);
            if (file == nullptr) { return; }
            file->cursor.place(server_.positionIn(file->text, found.front()));
            trail_.push_back(from);
            ++revision_;
        });
    }

    void CodeWorkspace::goBack()
    {
        if (trail_.empty()) { return; }
        const Place to = trail_.back();
        trail_.pop_back();
        (void)open(to.path, to.at);
    }

    std::vector<CodeMatch> CodeWorkspace::findInFiles(const TextSearch& search, std::size_t limit) const
    {
        std::vector<CodeMatch> matches;
        if (search.text.empty()) { return matches; }
        for (const std::string& name : projectFiles())
        {
            const std::string absolute = (root() / name).lexically_normal().string();
            const CodeFile* file = find(absolute);
            TextDocument read;
            if (file == nullptr)
            {
                std::error_code code;
                if (fs::file_size(absolute, code) > kLargestFile || code) { continue; }
                const std::optional<std::string> bytes = readFile(absolute);
                if (!bytes || !read.load(*bytes)) { continue; }
            }
            const TextDocument& text = file != nullptr ? file->text : read;
            for (const TextRange& range : text.findAll(search))
            {
                matches.push_back({name, range, text.line(range.start.line)});
                if (matches.size() == limit) { return matches; }
            }
        }
        return matches;
    }
}
