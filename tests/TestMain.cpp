// SPDX-License-Identifier: MS-PL
/**
 * @file TestMain.cpp
 * @brief Runs every registered test case. See TestHarness.hpp for why this is not GoogleTest.
 */

#include "TestHarness.hpp"

int main(int argc, char** argv)
{
    CnaStudioTest::Selection selection;
    if (!CnaStudioTest::parseSelection(argc, argv, selection)) { return 2; }
    if (!selection.list) { std::cout << "cna-studio tests\n\n"; }
    return CnaStudioTest::runAll(selection);
}
