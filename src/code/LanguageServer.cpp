// SPDX-License-Identifier: MS-PL
#include "CNA/Studio/Code/LanguageServer.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdlib>
#include <filesystem>
#include <utility>

#if !defined(_WIN32)
#    include <cerrno>
#    include <csignal>
#    include <cstring>
#    include <fcntl.h>
#    include <sys/socket.h>
#    include <sys/wait.h>
#    include <unistd.h>
#endif

namespace CNA::Studio
{
    namespace
    {
        JsonValue object(std::initializer_list<std::pair<const char*, JsonValue>> members)
        {
            JsonValue value = JsonValue::makeObject();
            for (const auto& [name, member] : members) { value.set(name, member); }
            return value;
        }

        std::string uriOf(const std::string& path)
        {
            std::string uri = "file://";
            for (const char c : path)
            {
                if (std::isalnum(static_cast<unsigned char>(c)) != 0 || std::string_view{"/-_.~"}.contains(c)) { uri += c; continue; }
                constexpr const char* kHex = "0123456789ABCDEF";
                const auto byte = static_cast<unsigned char>(c);
                uri += '%';
                uri += kHex[byte >> 4U];
                uri += kHex[byte & 15U];
            }
            return uri;
        }

        std::string pathOf(std::string_view uri)
        {
            if (uri.starts_with("file://")) { uri.remove_prefix(7); }
            std::string path;
            for (std::size_t i = 0; i < uri.size(); ++i)
            {
                unsigned value = 0;
                if (uri[i] == '%' && i + 2 < uri.size()
                    && std::from_chars(uri.data() + i + 1, uri.data() + i + 3, value, 16).ptr == uri.data() + i + 3)
                {
                    path += static_cast<char>(value);
                    i += 2;
                }
                else { path += uri[i]; }
            }
            return path;
        }

        std::size_t countOf(const JsonValue& value) { return static_cast<std::size_t>(std::max(0.0, value.asNumber())); }
        JsonValue numberOf(std::size_t value) { return JsonValue{static_cast<std::int64_t>(value)}; }
    }

    std::string LspFraming::frame(std::string_view body)
    {
        return "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + std::string{body};
    }

    std::vector<std::string> LspFraming::feed(std::string_view bytes)
    {
        buffer_ += bytes;
        std::vector<std::string> bodies;
        std::size_t used = 0;
        while (true)
        {
            const std::size_t end = buffer_.find("\r\n\r\n", used);
            if (end == std::string::npos) { break; }
            constexpr std::string_view kName = "content-length:";
            std::string header = buffer_.substr(used, end - used);
            std::transform(header.begin(), header.end(), header.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            const std::size_t at = header.rfind(kName);
            std::size_t length = 0;
            bool known = false;
            if (at != std::string::npos)
            {
                const std::size_t digits = header.find_first_not_of(' ', at + kName.size());
                if (digits != std::string::npos)
                {
                    known = std::from_chars(header.data() + digits, header.data() + header.size(), length).ec == std::errc{};
                }
            }
            if (!known) { used = end + 4; continue; }
            if (buffer_.size() - (end + 4) < length) { break; }
            bodies.push_back(buffer_.substr(end + 4, length));
            used = end + 4 + length;
        }
        buffer_.erase(0, used);
        return bodies;
    }

    std::string findLanguageServer()
    {
#if !defined(_WIN32)
        const char* path = std::getenv("PATH");
        const std::string entries = path != nullptr ? path : "";
        for (const char* name : {"clangd", "clangd-22", "clangd-21", "clangd-20", "clangd-19", "clangd-18", "clangd-17"})
        {
            for (std::size_t start = 0; start <= entries.size();)
            {
                const std::size_t end = std::min(entries.find(':', start), entries.size());
                const std::string candidate = entries.substr(start, end - start) + "/" + name;
                if (end > start && ::access(candidate.c_str(), X_OK) == 0) { return candidate; }
                start = end + 1;
            }
        }
#endif
        return {};
    }

    struct LanguageServer::Impl
    {
        int stream = -1;
        int process = -1;
        std::string unsent;

#if defined(_WIN32)
        std::string spawn(const std::vector<std::string>&, const std::string&) { return "language servers are not supported on Windows yet"; }
        std::string read(std::string&) { return "stopped"; }
        std::string flush() { return {}; }
        void end() {}
#else
        std::string spawn(const std::vector<std::string>& command, const std::string& directory)
        {
            int ends[2] = {-1, -1};
            // A socket rather than two pipes: writing to a server that died must not end Studio.
            if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, ends) != 0) { return std::strerror(errno); }
            std::vector<std::string> storage = command;
            std::vector<char*> arguments;
            for (std::string& argument : storage) { arguments.push_back(argument.data()); }
            arguments.push_back(nullptr);
            const pid_t child = ::fork();
            if (child == 0)
            {
                const int nowhere = ::open("/dev/null", O_WRONLY);
                if (::chdir(directory.c_str()) != 0 || ::dup2(ends[1], STDIN_FILENO) < 0 || ::dup2(ends[1], STDOUT_FILENO) < 0
                    || ::dup2(nowhere, STDERR_FILENO) < 0) { ::_exit(127); }
                ::execv(arguments[0], arguments.data());
                ::_exit(127);
            }
            ::close(ends[1]);
            if (child < 0) { ::close(ends[0]); return "it could not be started"; }
            ::fcntl(ends[0], F_SETFL, ::fcntl(ends[0], F_GETFL) | O_NONBLOCK);
            stream = ends[0];
            process = child;
            return {};
        }

        /** @brief Appends what arrived. Returns why nothing more will come, or an empty string. */
        std::string read(std::string& into)
        {
            char chunk[65536];
            while (true)
            {
                const ssize_t count = ::recv(stream, chunk, sizeof chunk, 0);
                if (count > 0) { into.append(chunk, static_cast<std::size_t>(count)); continue; }
                if (count < 0 && errno == EINTR) { continue; }
                if (count < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) { return {}; }
                return "the language server ended";
            }
        }

        std::string flush()
        {
            while (!unsent.empty())
            {
                const ssize_t count = ::send(stream, unsent.data(), unsent.size(), MSG_NOSIGNAL);
                if (count > 0) { unsent.erase(0, static_cast<std::size_t>(count)); continue; }
                if (count < 0 && errno == EINTR) { continue; }
                if (count < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) { return {}; }
                return "the language server ended";
            }
            return {};
        }

        void end()
        {
            if (stream >= 0) { ::close(stream); stream = -1; }
            if (process > 0)
            {
                // It keeps nothing that has to be saved, and a server in the middle of a parse
                // would make closing Studio wait.
                ::kill(process, SIGKILL);
                ::waitpid(process, nullptr, 0);
                process = -1;
            }
            unsent.clear();
        }
#endif
    };

    LanguageServer::LanguageServer() : impl_(std::make_unique<Impl>()) {}
    LanguageServer::~LanguageServer()
    {
        for (auto& [path, file] : files_) { *file.alive = false; }
        impl_->end();
    }

    bool LanguageServer::start(const std::string& executable, const std::string& projectRoot, const std::string& compileCommands)
    {
        stop();
        if (executable.empty()) { fail("clangd was not found"); return false; }
        std::vector<std::string> command{executable, "--log=error", "--header-insertion=never", "--pch-storage=memory", "-j=2"};
        if (!compileCommands.empty()) { command.push_back("--compile-commands-dir=" + compileCommands); }
        if (const std::string why = impl_->spawn(command, projectRoot); !why.empty()) { fail(executable + ": " + why); return false; }

        state_ = State::Starting;
        problem_.clear();
        const JsonValue capabilities = object({
            {"general", object({{"positionEncodings", JsonValue{JsonValue::Array{"utf-8", "utf-16"}}}})},
            {"textDocument", object({{"completion", object({{"completionItem", object({{"snippetSupport", false}})}})},
                                     {"publishDiagnostics", object({})},
                                     {"hover", object({{"contentFormat", JsonValue{JsonValue::Array{"plaintext"}}}})}})},
        });
        request("initialize", object({{"processId", nullptr}, {"rootUri", uriOf(projectRoot)}, {"capabilities", capabilities}}),
                [this](const JsonValue& result) {
                    utf8_ = result["capabilities"]["positionEncoding"].asString() == "utf-8" || result["offsetEncoding"].asString() == "utf-8";
                    state_ = State::Ready;
                    notify("initialized", JsonValue::makeObject());
                    for (auto& [path, file] : files_) { announce(path, file); }
                });
        return state_ != State::Failed;
    }

    void LanguageServer::stop()
    {
        impl_->end();
        framing_ = {};
        pending_.clear();
        newest_.clear();
        for (auto& [path, file] : files_) { file.announced = false; }
        state_ = State::Stopped;
    }

    void LanguageServer::fail(std::string why)
    {
        stop();
        problem_ = std::move(why);
        state_ = State::Failed;
    }

    void LanguageServer::poll()
    {
        if (state_ != State::Starting && state_ != State::Ready) { return; }
        std::string arrived;
        std::string why = impl_->read(arrived);
        for (const std::string& body : framing_.feed(arrived))
        {
            if (const JsonParseResult parsed = Json::parse(body); parsed.succeeded) { received(parsed.value); }
            if (state_ != State::Starting && state_ != State::Ready) { return; }  // A callback stopped it.
        }
        if (why.empty()) { why = impl_->flush(); }
        if (!why.empty()) { fail(why); }
    }

    void LanguageServer::send(JsonValue message)
    {
        if (state_ != State::Starting && state_ != State::Ready) { return; }
        message.set("jsonrpc", "2.0");
        impl_->unsent += LspFraming::frame(Json::write(message, false));
        (void)impl_->flush();  // A failure shows at the next poll.
    }

    void LanguageServer::notify(const std::string& method, JsonValue parameters)
    {
        send(object({{"method", method}, {"params", std::move(parameters)}}));
    }

    void LanguageServer::request(const std::string& method, JsonValue parameters, Handler handler)
    {
        const std::int64_t id = ++lastId_;
        newest_[method] = id;
        pending_[id] = [this, method, id, handler = std::move(handler)](const JsonValue& result) {
            if (newest_[method] == id) { handler(result); }
        };
        send(object({{"id", id}, {"method", method}, {"params", std::move(parameters)}}));
    }

    void LanguageServer::received(const JsonValue& message)
    {
        const std::string method = message["method"].asString();
        if (method.empty())
        {
            const auto found = pending_.find(static_cast<std::int64_t>(message["id"].asNumber()));
            if (found == pending_.end()) { return; }
            const Handler handler = std::move(found->second);
            pending_.erase(found);
            handler(message["result"]);  // Null after an error, which every handler reads as nothing found.
            return;
        }
        if (message.contains("id"))
        {
            // The server asks something. Nothing it can ask was offered to it; an answer is still due.
            send(object({{"id", message["id"]}, {"result", nullptr}}));
            return;
        }
        if (method != "textDocument/publishDiagnostics" || !diagnostics_) { return; }

        const JsonValue& parameters = message["params"];
        const std::string path = pathOf(parameters["uri"].asString());
        const auto file = files_.find(path);
        if (file == files_.end()) { return; }
        // Positions in a text that has changed since would point at the wrong place; the server is
        // reading the new one already.
        if (parameters.contains("version") && parameters["version"].asNumber() != static_cast<double>(file->second.document->revision())) { return; }
        std::vector<CodeDiagnostic> found;
        for (const JsonValue& item : parameters["diagnostics"].getElements())
        {
            const JsonValue& range = item["range"];
            found.push_back({{fromLsp(*file->second.document, range["start"]), fromLsp(*file->second.document, range["end"])},
                             item["severity"].asInt(1), item["message"].asString()});
        }
        diagnostics_(path, found);
    }

    JsonValue LanguageServer::toLsp(const TextDocument& document, TextPosition at) const
    {
        at = document.clamp(at);
        return object({{"line", numberOf(at.line)}, {"character", numberOf(utf8_ ? at.byte : document.utf16Column(at))}});
    }

    TextPosition LanguageServer::fromLsp(const TextDocument& document, const JsonValue& position) const
    {
        return positionIn(document, {{}, countOf(position["line"]), countOf(position["character"])});
    }

    TextPosition LanguageServer::positionIn(const TextDocument& document, const CodeLocation& location) const
    {
        return utf8_ ? document.clamp({location.line, location.character}) : document.fromUtf16(location.line, location.character);
    }

    void LanguageServer::open(const std::string& path, TextDocument& document)
    {
        close(path);
        File& file = files_[path];
        file.document = &document;
        file.alive = std::make_shared<bool>(true);
        document.addListener([this, path, &document, alive = file.alive](const TextChange& change) {
            if (!*alive || state_ != State::Ready) { return; }
            const TextRange& range = utf8_ ? change.range : change.utf16;
            const auto point = [](TextPosition at) { return object({{"line", numberOf(at.line)}, {"character", numberOf(at.byte)}}); };
            const JsonValue edit = object({{"range", object({{"start", point(range.start)}, {"end", point(range.end)}})}, {"text", std::string{change.text}}});
            notify("textDocument/didChange", object({{"textDocument", object({{"uri", uriOf(path)}, {"version", document.revision()}})},
                                                     {"contentChanges", JsonValue{JsonValue::Array{edit}}}}));
        });
        if (state_ == State::Ready) { announce(path, file); }
    }

    void LanguageServer::announce(const std::string& path, File& file)
    {
        if (file.announced) { return; }
        file.announced = true;
        notify("textDocument/didOpen", object({{"textDocument", object({{"uri", uriOf(path)}, {"languageId", "cpp"},
                                                                       {"version", file.document->revision()}, {"text", file.document->bytes()}})}}));
    }

    void LanguageServer::close(const std::string& path)
    {
        const auto found = files_.find(path);
        if (found == files_.end()) { return; }
        *found->second.alive = false;
        if (found->second.announced) { notify("textDocument/didClose", object({{"textDocument", object({{"uri", uriOf(path)}})}})); }
        files_.erase(found);
    }

    void LanguageServer::saved(const std::string& path)
    {
        if (state_ == State::Ready && files_.contains(path)) { notify("textDocument/didSave", object({{"textDocument", object({{"uri", uriOf(path)}})}})); }
    }

    void LanguageServer::ask(const std::string& method, const std::string& path, TextPosition at, Handler handler)
    {
        const auto found = files_.find(path);
        if (state_ != State::Ready || found == files_.end()) { handler(JsonValue{}); return; }
        request(method, object({{"textDocument", object({{"uri", uriOf(path)}})}, {"position", toLsp(*found->second.document, at)}}), std::move(handler));
    }

    void LanguageServer::complete(const std::string& path, TextPosition at, std::function<void(std::vector<CodeCompletion>)> answer)
    {
        ask("textDocument/completion", path, at, [this, path, at, answer = std::move(answer)](const JsonValue& result) {
            std::vector<CodeCompletion> found;
            const auto file = files_.find(path);
            if (file == files_.end()) { answer({}); return; }
            const TextDocument& document = *file->second.document;
            const TextRange word{document.wordAt(at).start, document.clamp(at)};
            for (const JsonValue& item : (result.isArray() ? result : result["items"]).getElements())
            {
                CodeCompletion completion;
                completion.label = item["label"].asString();
                completion.label.erase(0, completion.label.find_first_not_of(" \xE2\x80\xA2"));
                completion.detail = item["detail"].asString();
                const JsonValue& edit = item["textEdit"];
                completion.insertText = edit.isObject() ? edit["newText"].asString() : item["insertText"].asString(completion.label);
                completion.replaces = edit.isObject() ? TextRange{fromLsp(document, edit["range"]["start"]), fromLsp(document, edit["range"]["end"])} : word;
                found.push_back(std::move(completion));
            }
            answer(std::move(found));
        });
    }

    void LanguageServer::definition(const std::string& path, TextPosition at, std::function<void(std::vector<CodeLocation>)> answer)
    {
        ask("textDocument/definition", path, at, [answer = std::move(answer)](const JsonValue& result) {
            std::vector<CodeLocation> found;
            for (const JsonValue& item : result.isArray() ? result.getElements() : JsonValue::Array{result})
            {
                if (!item.isObject()) { continue; }
                const JsonValue& start = item["range"]["start"];
                found.push_back({pathOf(item["uri"].asString()), countOf(start["line"]), countOf(start["character"])});
            }
            answer(std::move(found));
        });
    }

    void LanguageServer::hover(const std::string& path, TextPosition at, std::function<void(std::string)> answer)
    {
        ask("textDocument/hover", path, at, [answer = std::move(answer)](const JsonValue& result) {
            const JsonValue& contents = result["contents"];
            answer(contents.isObject() ? contents["value"].asString() : contents.asString());
        });
    }
}
