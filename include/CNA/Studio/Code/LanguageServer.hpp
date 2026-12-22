#pragma once

/**
 * @file LanguageServer.hpp
 * @brief Talks to clangd: completion, diagnostics, go to definition, hover.
 *
 * clangd is a separate process. Nothing here waits for it: requests are answered through callbacks
 * from @ref poll, and when it is missing or dies, the editor is an editor without these helps.
 *
 * Positions are those of TextDocument. The server is asked to count in UTF-8 and, if it insists on
 * UTF-16, the conversion happens here.
 *
 * SPDX-License-Identifier: MS-PL
 */

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "CNA/Studio/Code/TextDocument.hpp"
#include "CNA/Studio/Core/Json.hpp"

namespace CNA::Studio
{
    struct CodeDiagnostic
    {
        TextRange range;
        int severity = 1;  ///< 1 error, 2 warning, 3 information, 4 hint.
        std::string message;
    };

    struct CodeCompletion
    {
        std::string label;
        std::string insertText;
        std::string detail;
        TextRange replaces;
    };

    struct CodeLocation
    {
        std::string path;
        std::size_t line = 0;
        /** @brief In the server's units, for the file may not be open. See LanguageServer::positionIn. */
        std::size_t character = 0;
    };

    /** @brief Splits a byte stream into the messages of the language server protocol. */
    class LspFraming
    {
    public:
        [[nodiscard]] static std::string frame(std::string_view body);
        /** @brief Returns the bodies that are complete. Bytes that are no header are skipped. */
        [[nodiscard]] std::vector<std::string> feed(std::string_view bytes);

    private:
        std::string buffer_;
    };

    class LanguageServer
    {
    public:
        enum class State { Stopped, Starting, Ready, Failed };

        LanguageServer();
        ~LanguageServer();
        LanguageServer(const LanguageServer&) = delete;
        LanguageServer& operator=(const LanguageServer&) = delete;

        /**
         * @brief Starts @p executable for a project.
         *
         * @p compileCommands is the directory with the project's `compile_commands.json`; without one
         * clangd guesses. False, with @ref problem set, when it did not start.
         */
        bool start(const std::string& executable, const std::string& projectRoot, const std::string& compileCommands);
        void stop();
        /** @brief Reads what arrived and calls back. Call it once a frame. */
        void poll();

        [[nodiscard]] State state() const { return state_; }
        [[nodiscard]] const std::string& problem() const { return problem_; }

        /** @brief Follows @p document under @p path until @ref close. The document must outlive that. */
        void open(const std::string& path, TextDocument& document);
        void close(const std::string& path);
        /** @brief Tells the server the file was written, which makes it look at the files that include it. */
        void saved(const std::string& path);

        using DiagnosticsCallback = std::function<void(const std::string& path, const std::vector<CodeDiagnostic>&)>;
        void onDiagnostics(DiagnosticsCallback callback) { diagnostics_ = std::move(callback); }

        /** @brief A newer request of the same kind makes an older one's answer be dropped. */
        void complete(const std::string& path, TextPosition at, std::function<void(std::vector<CodeCompletion>)> answer);
        void definition(const std::string& path, TextPosition at, std::function<void(std::vector<CodeLocation>)> answer);
        void hover(const std::string& path, TextPosition at, std::function<void(std::string)> answer);

        /** @brief Where a location lies in its file, once that is open. */
        [[nodiscard]] TextPosition positionIn(const TextDocument& document, const CodeLocation& location) const;

    private:
        struct Impl;
        struct File
        {
            TextDocument* document = nullptr;
            std::shared_ptr<bool> alive;
            bool announced = false;
        };
        using Handler = std::function<void(const JsonValue&)>;

        void send(JsonValue message);
        void notify(const std::string& method, JsonValue parameters);
        void request(const std::string& method, JsonValue parameters, Handler handler);
        void ask(const std::string& method, const std::string& path, TextPosition at, Handler handler);
        void announce(const std::string& path, File& file);
        void received(const JsonValue& message);
        void fail(std::string why);
        [[nodiscard]] JsonValue toLsp(const TextDocument& document, TextPosition at) const;
        [[nodiscard]] TextPosition fromLsp(const TextDocument& document, const JsonValue& position) const;

        std::unique_ptr<Impl> impl_;
        LspFraming framing_;
        State state_ = State::Stopped;
        std::string problem_;
        bool utf8_ = false;
        std::int64_t lastId_ = 0;
        std::map<std::int64_t, Handler> pending_;
        std::map<std::string, std::int64_t> newest_;  ///< By method.
        std::map<std::string, File> files_;
        DiagnosticsCallback diagnostics_;
    };

    /** @brief clangd on the PATH, under its plain name or with a version. Empty when there is none. */
    [[nodiscard]] std::string findLanguageServer();
}
