// SPDX-License-Identifier: MS-PL
/**
 * @file StudioSavedLayoutTests.cpp
 * @brief Arrangements saved under a name (plan.md STUDIO-05010).
 *
 * The file half and the menu half fail differently. The file has to survive a second Studio
 * writing beside it and a document written before named layouts existed; the menu has to stop
 * naming a layout the moment it is deleted, and has to ask before deleting one at all — a
 * workspace somebody spent ten minutes on is not undoable.
 */

#include "TestHarness.hpp"

#include "CNA/Studio/Core/StudioMath.hpp"
#include "CNA/Studio/Ui/StudioLog.hpp"
#include "CNA/Studio/Ui/UiDrawData.hpp"
#include "CNA/Studio/Ui/UiInputState.hpp"
#include "CNA/Studio/UiCore/StudioActionRegistry.hpp"
#include "CNA/Studio/UiCore/StudioDockTree.hpp"
#include "CNA/Studio/UiCore/UiRect.hpp"
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string_view>
#include <unordered_map>
#include "CNA/Studio/UiCore/StudioWorkspaceStore.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

using namespace CNA::Studio;

namespace
{
    constexpr float kWidth = 1280.0f;
    constexpr float kHeight = 720.0f;

    /** @brief A workspace file in a temporary directory, removed on the way out. */
    class ScopedWorkspace
    {
    public:
        explicit ScopedWorkspace(const std::string& name)
        {
            directory_ = std::filesystem::temp_directory_path()
                       / ("cna-studio-layouts-" + name + "-" + std::to_string(counter()++));
            std::error_code code;
            std::filesystem::remove_all(directory_, code);
            std::filesystem::create_directories(directory_, code);
        }

        ~ScopedWorkspace()
        {
            std::error_code code;
            std::filesystem::remove_all(directory_, code);
        }

        ScopedWorkspace(const ScopedWorkspace&) = delete;
        ScopedWorkspace& operator=(const ScopedWorkspace&) = delete;

        [[nodiscard]] std::string path() const
        {
            return (directory_ / StudioWorkspaceStore::kFileName).generic_string();
        }

        void write(const std::string& contents) const
        {
            std::ofstream stream{std::filesystem::path{path()}, std::ios::binary | std::ios::trunc};
            stream << contents;
        }

    private:
        static int& counter() { static int value = 0; return value; }
        std::filesystem::path directory_;
    };

}

// --- The file ----------------------------------------------------------------------------------

CNA_STUDIO_TEST(ALayoutFileWithARubbishNameIsReadWithoutIt)
{
    // Plain JSON in the user's configuration directory, so a name that never went through
    // saveNamed is an ordinary thing to find rather than a corruption.
    const ScopedWorkspace workspace{"rubbish"};
    workspace.write(R"({"fileVersion":2,"layout":{"version":1,"root":)"
                    R"({"kind":"leaf","panels":["viewport"],"active":0}},)"
                    R"("named":[{"name":"   ","layout":{}},)"
                    R"({"name":"Real","layout":{"version":1,"root":)"
                    R"({"kind":"leaf","panels":["viewport"],"active":0}}}]})");

    const StudioWorkspaceDocument stored = StudioWorkspaceStore{workspace.path()}.load();
    CNA_STUDIO_EXPECT(stored.found);
    CNA_STUDIO_EXPECT_EQ(stored.named.size(), std::size_t{1});
    CNA_STUDIO_EXPECT_EQ(stored.named.front().name, std::string{"Real"});
}

// --- The menu ----------------------------------------------------------------------------------

