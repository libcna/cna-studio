// SPDX-License-Identifier: MS-PL
/**
 * @file TestMain.cpp
 * @brief Runs every registered test case. See TestHarness.hpp for why this is not GoogleTest.
 */

#include "TestHarness.hpp"

#include <filesystem>

#if !defined(_WIN32)
#    include <cstdlib>
#    include <unistd.h>
#endif

int main(int argc, char** argv)
{
    CnaStudioTest::Selection selection;
    if (!CnaStudioTest::parseSelection(argc, argv, selection)) { return 2; }
    if (!selection.list) { std::cout << "cna-studio tests\n\n"; }
#if defined(_WIN32)
    return CnaStudioTest::runAll(selection);
#else
    // Shards run at the same time and number their temporary directories alike. Each gets a place of
    // its own, which also takes away what a test leaves behind.
    std::error_code ignored;
    const std::filesystem::path place =
        std::filesystem::temp_directory_path(ignored) / ("cna-studio-tests-" + std::to_string(::getpid()));
    std::filesystem::create_directories(place, ignored);
    ::setenv("TMPDIR", place.c_str(), 1);
    // Nor does a test write into the user's settings and recovered work.
    ::setenv("XDG_CONFIG_HOME", (place / "config").c_str(), 1);
    ::setenv("XDG_STATE_HOME", (place / "state").c_str(), 1);
    const int result = CnaStudioTest::runAll(selection);
    std::filesystem::remove_all(place, ignored);
    return result;
#endif
}
