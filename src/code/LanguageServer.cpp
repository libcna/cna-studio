// SPDX-License-Identifier: MS-PL
#include "CNA/Studio/Code/LanguageServer.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdlib>
#include <filesystem>
#include <utility>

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

    std::string findLanguageServer() { return findTool({"clangd", "clangd-22", "clangd-21", "clangd-20", "clangd-19", "clangd-18", "clangd-17"}); }

    LanguageServer::LanguageServer() = default;
    LanguageServer::~LanguageServer()
    {
        for (auto& [path, file] : files_) { *file.alive = false; }
        process_.end();
    }

    bool LanguageServer::start(const std::string& executable, const std::string& projectRoot, const std::string& compileCommands)
    {
        stop();
        if (executable.empty()) { fail("clangd was not found"); return false; }
        std::vector<std::string> command{executable, "--log=error", "--header-insertion=never", "--pch-storage=memory", "-j=2"};
        if (!compileCommands.empty()) { command.push_back("--compile-commands-dir=" + compileCommands); }
        if (const std::string why = process_.start(command, projectRoot); !why.empty()) { fail(executable + ": " + why); return false; }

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
        process_.end();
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
        std::string why = process_.read(arrived);
        for (const std::string& body : framing_.feed(arrived))
        {
            if (const JsonParseResult parsed = Json::parse(body); parsed.succeeded) { received(parsed.value); }
            if (state_ != State::Starting && state_ != State::Ready) { return; }  // A callback stopped it.
        }
        if (why.empty()) { why = process_.flush(); }
        if (!why.empty()) { fail("the language server " + why); }
    }

    void LanguageServer::send(JsonValue message)
    {
        if (state_ != State::Starting && state_ != State::Ready) { return; }
        message.set("jsonrpc", "2.0");
        process_.send(LspFraming::frame(Json::write(message, false)));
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
