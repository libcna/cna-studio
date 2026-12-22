// SPDX-License-Identifier: MS-PL
#include "CNA/Studio/Code/Breakpoints.hpp"

#include <filesystem>
#include <optional>

namespace fs = std::filesystem;

namespace CNA::Studio
{
    const Breakpoints::Lines& Breakpoints::in(const std::string& path) const
    {
        static const Lines none;
        const auto found = files_.find(path);
        return found == files_.end() ? none : found->second;
    }

    void Breakpoints::toggle(const std::string& path, std::size_t line)
    {
        Lines lines = in(path);
        if (lines.erase(line) == 0) { lines.insert(line); }
        set(path, std::move(lines));
    }

    void Breakpoints::set(const std::string& path, Lines lines)
    {
        if (lines == in(path)) { return; }
        if (lines.empty()) { files_.erase(path); } else { files_[path] = std::move(lines); }
        ++revision_;
    }

    void Breakpoints::clear()
    {
        if (files_.empty()) { return; }
        files_.clear();
        ++revision_;
    }

    void Breakpoints::edited(const std::string& path, const TextChange& change)
    {
        const TextPosition start = change.range.start, end = change.range.end, now = change.newEnd;
        if (start.line == end.line && now.line == end.line) { return; }
        const auto moved = [&](std::size_t line) -> std::optional<std::size_t> {
            if (line < start.line) { return line; }
            if (line > end.line) { return line - end.line + now.line; }
            // All that was written or taken out lies before the line's text.
            if (line == end.line && start.byte == 0 && (end.byte == 0 || line > start.line)) { return now.line; }
            if (line == start.line && (start.byte > 0 || start.line == end.line)) { return line; }
            return std::nullopt;  // Its text is gone.
        };
        Lines lines;
        for (const std::size_t line : in(path)) { if (const auto to = moved(line)) { lines.insert(*to); } }
        set(path, std::move(lines));
    }

    JsonValue Breakpoints::toJson(const std::string& root) const
    {
        JsonValue value = JsonValue::makeObject();
        for (const auto& [path, lines] : files_)
        {
            const fs::path inside = fs::path{path}.lexically_relative(fs::path{root}.lexically_normal());
            if (inside.empty() || *inside.begin() == "..") { continue; }
            JsonValue::Array numbers;
            // As an editor shows them, for whoever reads the file.
            for (const std::size_t line : lines) { numbers.emplace_back(static_cast<std::int64_t>(line + 1)); }
            value.set(inside.generic_string(), JsonValue{std::move(numbers)});
        }
        return value;
    }

    void Breakpoints::fromJson(const JsonValue& value, const std::string& root)
    {
        files_.clear();
        ++revision_;
        if (!value.isObject()) { return; }
        for (const auto& [name, numbers] : value.getMembers())
        {
            const fs::path inside = fs::path{name}.lexically_normal();
            if (!numbers.isArray() || inside.empty() || inside.is_absolute() || *inside.begin() == "..") { continue; }
            Lines lines;
            for (const JsonValue& number : numbers.getElements()) { if (number.asNumber() >= 1 && number.asNumber() < 1e9) { lines.insert(static_cast<std::size_t>(number.asNumber()) - 1); } }
            if (!lines.empty()) { files_[(fs::path{root} / inside).lexically_normal().string()] = std::move(lines); }
        }
    }
}
