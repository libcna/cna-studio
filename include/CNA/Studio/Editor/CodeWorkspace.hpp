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

    struct CodeMatch
    {
        std::string file;  ///< As the project knows it.
        TextRange range;
        std::string line;
    };

    class CodeWorkspace
    {
    public:
        explicit CodeWorkspace(EditorSession& session);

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

        /** @brief Used instead of looking for clangd; "-" for none. */
        std::string serverExecutable;

    private:
        struct Place { std::string path; TextPosition at; };

        void startServer();
        void projectChanged();
        void lookOutside();
        [[nodiscard]] std::filesystem::path root() const;
        [[nodiscard]] CodeFile* find(const std::string& absolute) const;

        EditorSession& session_;
        std::vector<std::unique_ptr<CodeFile>> files_;
        CodeFile* active_ = nullptr;
        std::vector<Place> trail_;
        LanguageServer server_;
        std::string project_;           ///< The root the files and the server belong to.
        std::string compileCommands_;   ///< What the server was started with.
        std::filesystem::file_time_type commandsWritten_;
        std::uint64_t revision_ = 1;
        std::chrono::steady_clock::time_point nextLook_;
    };
}
