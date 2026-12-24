// SPDX-License-Identifier: MS-PL
#include "CNA/Gameplay/Progress.hpp"

#include "CNA/Studio/Core/StudioFileWrite.hpp"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iterator>

#if defined(__EMSCRIPTEN__)
#include <emscripten.h>
#endif

namespace CNA::Gameplay
{
    namespace
    {
        constexpr int kVersion = 1;

        std::filesystem::path environment(const char* name)
        {
#if defined(_WIN32)
            const std::wstring wide{name, name + std::char_traits<char>::length(name)};
            const wchar_t* value = _wgetenv(wide.c_str());
            return value != nullptr ? std::filesystem::path{value} : std::filesystem::path{};
#else
            const char* value = std::getenv(name);
            return value != nullptr ? std::filesystem::path{value} : std::filesystem::path{};
#endif
        }

#if defined(__EMSCRIPTEN__)
        // The files of a page are gone with it; the browser keeps texts by name.
        EM_JS(char*, cnaKept, (const char* name), {
            try { const text = localStorage.getItem(UTF8ToString(name)); return text === null ? 0 : stringToNewUTF8(text); } catch (e) { return 0; }
        });
        EM_JS(int, cnaKeep, (const char* name, const char* text), {
            try { localStorage.setItem(UTF8ToString(name), UTF8ToString(text)); return 1; } catch (e) { return 0; }
        });
        EM_JS(void, cnaForget, (const char* name), { try { localStorage.removeItem(UTF8ToString(name)); } catch (e) {} });
#endif
    }

    std::filesystem::path saveDirectory(const std::string& game)
    {
        std::string name;
        for (const char c : game) { name += static_cast<unsigned char>(c) < 0x20 || std::string_view{"/\\:*?\"<>|"}.contains(c) ? '_' : c; }
        while (!name.empty() && (name.back() == '.' || name.back() == ' ')) { name.pop_back(); }
        if (name.empty()) { name = "Game"; }
        const std::filesystem::path own{std::u8string{name.begin(), name.end()}};
#if defined(__EMSCRIPTEN__)
        return own;
#elif defined(_WIN32)
        const std::filesystem::path base = environment("APPDATA");
        return base.empty() ? base : base / own;
#else
        std::filesystem::path base = environment("XDG_DATA_HOME");
        if (!base.is_absolute()) { base = environment("HOME"); if (base.empty()) { return {}; } base = base / ".local" / "share"; }
        return base / own;
#endif
    }

    std::string Progress::file(const std::string& slot) const
    {
        const std::string& name = slot.empty() ? slot_ : slot;
        const auto plain = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_'; };
        // A name out of the game's text field must not become a path.
        return directory_.empty() || name.empty() || name.size() > 64 || !std::ranges::all_of(name, plain) ? std::string{} : name + ".json";
    }

    std::string Progress::save(const std::string& slot) const
    {
        const std::string name = file(slot);
        if (name.empty()) { return directory_.empty() ? "there is no directory to save in" : "'" + (slot.empty() ? slot_ : slot) + "' cannot be the name of a slot"; }
        Studio::JsonValue root = Studio::JsonValue::makeObject();
        root.set("version", Studio::JsonValue{kVersion});
        root.set("values", values_);
        const std::string text = Studio::Json::write(root) + "\n";
#if defined(__EMSCRIPTEN__)
        return cnaKeep((directory_ / name).c_str(), text.c_str()) != 0 ? std::string{} : "the browser keeps nothing for this page";
#else
        std::error_code failed;
        std::filesystem::create_directories(directory_, failed);
        const Studio::StudioFileWriteResult written = Studio::studioWriteFileAtomically(directory_ / name, text, Studio::StudioWriteCare::Durable);
        return written.succeeded ? std::string{} : written.error;
#endif
    }

    std::string Progress::load(const std::string& slot)
    {
        const std::string name = file(slot);
        if (name.empty()) { return "there is no such slot"; }
        std::string text;
#if defined(__EMSCRIPTEN__)
        char* kept = cnaKept((directory_ / name).c_str());
        if (kept == nullptr) { return "nothing was saved"; }
        text = kept;
        std::free(kept);
#else
        std::ifstream stream{directory_ / name, std::ios::binary};
        if (!stream) { return "nothing was saved"; }
        text.assign(std::istreambuf_iterator<char>{stream}, {});
#endif
        const Studio::JsonParseResult read = Studio::Json::parse(text);
        if (!read.succeeded || !read.value["values"].isObject()) { return "what was saved is damaged"; }
        if (read.value["version"].asInt(0) != kVersion) { return "it was saved by another version of the game"; }
        values_ = read.value["values"];
        return {};
    }

    bool Progress::isSaved(const std::string& slot) const
    {
        const std::string name = file(slot);
        if (name.empty()) { return false; }
#if defined(__EMSCRIPTEN__)
        char* kept = cnaKept((directory_ / name).c_str());
        std::free(kept);
        return kept != nullptr;
#else
        std::error_code ignored;
        return std::filesystem::is_regular_file(directory_ / name, ignored);
#endif
    }

    void Progress::erase(const std::string& slot) const
    {
        const std::string name = file(slot);
        if (name.empty()) { return; }
#if defined(__EMSCRIPTEN__)
        cnaForget((directory_ / name).c_str());
#else
        std::error_code ignored;
        std::filesystem::remove(directory_ / name, ignored);
#endif
    }
}
