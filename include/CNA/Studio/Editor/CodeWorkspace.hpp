// SPDX-License-Identifier: MS-PL
#pragma once

/**
 * @file CNA/Studio/Editor/CodeWorkspace.hpp
 * @brief The project's source files that are open for editing, and clangd's knowledge of them. No window.
 */

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "CNA/Studio/Code/Breakpoints.hpp"
#include "CNA/Studio/Code/CodeCursor.hpp"
#include "CNA/Studio/Code/CppHighlighter.hpp"
#include "CNA/Studio/Code/LanguageServer.hpp"
#include "CNA/Studio/Code/TextDocument.hpp"

namespace CNA::Studio::Editor
{
    class EditorSession;

    /** @brief One open file. */
    class CodeFile
    {
    public:
        explicit CodeFile(std::string absolutePath) : path(std::move(absolutePath)) {}

        const std::string path;       ///< Absolute.
        std::string name;             ///< As the project knows it, such as `Source/Mover.cpp`.
        bool readOnly = false;        ///< Not the project's own, such as a header of the SDK.
        TextDocument text;
        CppHighlighter colours{text};
        CodeCursor cursor{text};
        std::vector<CodeDiagnostic> problems;
        bool changedOutside = false;  ///< Another program wrote it while there were unsaved changes here.
        double scrollX = 0, scrollY = 0;

    private:
        friend class CodeWorkspace;
        std::filesystem::file_time_type written_;
    };

    /** @brief What a debugger is asked about the name at @p at: the name with all that leads to it, such as `body.at.x`. */
    [[nodiscard]] std::string studioExpressionAt(const TextDocument& text, const TextPosition& at);

    struct CodeMatch
    {
        std::string file;  ///< As the project knows it.
        TextRange range;
        std::string line;
    };

    /** @brief Source text that was not saved when Studio ended. */
    struct UnsavedCode
    {
        std::int64_t savedAtSeconds = 0;
        std::vector<std::pair<std::string, std::string>> files;  ///< Each as the project names it, and its bytes.
    };

    class CodeWorkspace
    {
    public:
        explicit CodeWorkspace(EditorSession& session);
        ~CodeWorkspace();

        /** @brief The project's text files, sources first, as paths in the project. */
        [[nodiscard]] std::vector<std::string> projectFiles() const;

        /**
         * @brief Shows a file, opening it if it is not open.
         * @param path Absolute, or in the project.
         * @param at Where to put the caret.
         * @param problem Why there is none.
         */
        CodeFile* open(const std::string& path, const std::optional<TextPosition>& at = {}, std::string* problem = nullptr);
        [[nodiscard]] CodeFile* active() const { return active_; }
        void activate(CodeFile* file);
        /** @brief Forgets the file and its unsaved changes. */
        void close(CodeFile* file);
        [[nodiscard]] const std::vector<std::unique_ptr<CodeFile>>& files() const { return files_; }

        /** @return What went wrong, or nothing. */
        std::string save(CodeFile& file);
        std::string saveAll();
        [[nodiscard]] bool isModified() const;

        /** @brief Once per frame: the language server's answers, and files that other programs wrote. */
        void poll();

        /** @brief What to tell the user about completion and checking. Empty when they work. */
        [[nodiscard]] std::string help() const;
        /** @brief Suggestions for what is being written at the caret of the active file. */
        void complete(std::function<void(std::vector<CodeCompletion>)> answer);
        /** @brief Opens where the name at @p at is defined. */
        void goToDefinition(const TextPosition& at);
        /** @brief Goes to where the last jump began. */
        void goBack();
        [[nodiscard]] bool canGoBack() const { return !trail_.empty(); }
        void describe(const TextPosition& at, std::function<void(std::string)> answer);

        /** @brief Searches the project, unsaved text included. At most @p limit matches. */
        [[nodiscard]] std::vector<CodeMatch> findInFiles(const TextSearch& search, std::size_t limit = 1000) const;

        /** @brief Changes when files are opened, closed, activated, saved, or get other problems. */
        [[nodiscard]] std::uint64_t revision() const { return revision_; }

        /** @brief Sets a breakpoint at the caret's line of the active file, or takes it away. */
        void toggleBreakpoint();
        [[nodiscard]] const Breakpoints::Lines& breakpointsIn(const CodeFile& file) const;
        /** @brief Whether the running game has code at that breakpoint, as far as that is known. */
        [[nodiscard]] bool isReachable(const CodeFile& file, std::size_t line) const;
        /** @brief Changes when either of those does, or @ref haltedAt. */
        [[nodiscard]] std::uint64_t breakpointRevision() const;
        /** @brief Where a debugged game has stopped, and the call the debugger knows it by. An empty path is nowhere. */
        void setHaltedAt(const std::string& path, std::size_t line, std::int64_t frame = 0);
        [[nodiscard]] std::optional<std::size_t> haltedAt(const CodeFile& file) const;
        /** @brief Where breakpoints are kept from one run to the next; nowhere when it is empty. */
        std::string breakpointFile;

        /**
         * @brief Unsaved text an earlier run of Studio left for this project, or nothing.
         *
         * While files are modified their text is written beside the scenes' snapshots, as often as those.
         */
        [[nodiscard]] const std::optional<UnsavedCode>& unsavedCode() const { return unsaved_; }
        /** @brief Opens those files with the text they had. They stay modified, and undo leads to what is saved. */
        void recoverCode();
        void discardUnsavedCode();

        /** @brief Used instead of looking for clangd; "-" for none. */
        std::string serverExecutable;

    private:
        struct Place { std::string path; TextPosition at; };

        void startServer();
        void projectChanged();
        void lookOutside();
        void readBreakpoints();
        void keepBreakpoints();
        [[nodiscard]] std::filesystem::path unsavedFile() const;
        void readUnsaved();
        void keepUnsaved();
        [[nodiscard]] std::filesystem::path root() const;
        [[nodiscard]] CodeFile* find(const std::string& absolute) const;

        EditorSession& session_;
        std::vector<std::unique_ptr<CodeFile>> files_;
        CodeFile* active_ = nullptr;
        std::vector<Place> trail_;
        Place halted_;
        std::int64_t haltedFrame_ = 0;
        std::uint64_t haltedRevision_ = 1;
        std::uint64_t breakpointsKept_ = 0;
        LanguageServer server_;
        std::string project_;           ///< The root the files and the server belong to.
        std::string compileCommands_;   ///< What the server was started with.
        std::filesystem::file_time_type commandsWritten_;
        std::uint64_t revision_ = 1;
        std::optional<UnsavedCode> unsaved_;
        std::vector<std::pair<const CodeFile*, std::int64_t>> unsavedKept_;  ///< What the file on disk holds: which texts, and which state of each.
        std::chrono::steady_clock::time_point nextKeep_;
        bool unsavedFailed_ = false;
        std::chrono::steady_clock::time_point nextLook_;
    };
}
