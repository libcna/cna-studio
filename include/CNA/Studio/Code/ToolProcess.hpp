#pragma once

/**
 * @file ToolProcess.hpp
 * @brief A program of the C++ toolchain that is talked to over its standard input and output.
 *
 * clangd and the debuggers speak two protocols with one framing. Nothing here blocks.
 *
 * SPDX-License-Identifier: MS-PL
 */

#include <string>
#include <string_view>
#include <vector>

namespace CNA::Studio
{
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

    /** @brief The first of @p names that is a program on the PATH, or an empty string. */
    [[nodiscard]] std::string findTool(const std::vector<std::string>& names);

    class ToolProcess
    {
    public:
        ToolProcess() = default;
        ~ToolProcess() { end(); }
        ToolProcess(const ToolProcess&) = delete;
        ToolProcess& operator=(const ToolProcess&) = delete;

        /** @brief Runs @p command, whose first part is a path, in @p directory. Returns what is wrong. */
        std::string start(const std::vector<std::string>& command, const std::string& directory);
        /** @brief Appends what arrived. Returns why nothing more will come, such as "ended", or an empty string. */
        std::string read(std::string& into);
        /** @brief Sends as much as the program takes now, and the rest with later calls of @ref flush. */
        void send(std::string_view bytes);
        std::string flush();
        /** @brief Ends it at once: neither kind of program keeps anything that has to be saved. */
        void end();

    private:
        int stream_ = -1;
        int process_ = -1;
        std::string unsent_;
    };
}
