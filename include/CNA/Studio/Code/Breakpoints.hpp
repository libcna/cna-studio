#pragma once

/**
 * @file Breakpoints.hpp
 * @brief The lines of the source files where a debugged game is to stop.
 *
 * SPDX-License-Identifier: MS-PL
 */

#include <cstdint>
#include <map>
#include <set>
#include <string>

#include "CNA/Studio/Code/TextDocument.hpp"
#include "CNA/Studio/Core/Json.hpp"

namespace CNA::Studio
{
    /** @brief Files are absolute paths, lines count from 0. */
    class Breakpoints
    {
    public:
        using Lines = std::set<std::size_t>;

        [[nodiscard]] const std::map<std::string, Lines>& files() const { return files_; }
        [[nodiscard]] const Lines& in(const std::string& path) const;
        [[nodiscard]] bool contains(const std::string& path, std::size_t line) const { return in(path).contains(line); }
        void toggle(const std::string& path, std::size_t line);
        void set(const std::string& path, Lines lines);
        void clear();
        /** @brief Moves those of @p path with the text that was edited. */
        void edited(const std::string& path, const TextChange& change);

        /** @brief Changes with every change. */
        [[nodiscard]] std::uint64_t revision() const { return revision_; }

        /** @brief With the files as paths inside @p root; those outside it are left out. */
        [[nodiscard]] JsonValue toJson(const std::string& root) const;
        /** @brief Replaces what is there. What cannot be read is left out. */
        void fromJson(const JsonValue& value, const std::string& root);

    private:
        std::map<std::string, Lines> files_;  ///< Without empty ones.
        std::uint64_t revision_ = 1;
    };
}
