// SPDX-License-Identifier: MS-PL
#pragma once

/**
 * @file TestHarness.hpp
 * @brief A tiny assertion harness, so the test suite needs no third-party dependency.
 *
 * The editor core deliberately has zero external dependencies (ANALYSIS.md decision D-12), and a
 * test framework would be the first one to sneak back in. This is about eighty lines and covers
 * what these tests need: named cases, assertions with file and line, and a non-zero exit code on
 * failure so CTest notices.
 *
 * When the suite outgrows this -- parameterised cases, fixtures, death tests -- adopting GoogleTest
 * is a contained change, because nothing outside this header knows how assertions are spelled.
 */

#include <cstdlib>
#include <functional>
#include <cstdio>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace CnaStudioTest
{
    /** @brief One registered test case. */
    struct TestCase
    {
        std::string name;
        std::function<void()> body;
    };

    /** @brief Returns the mutable global registry. */
    inline std::vector<TestCase>& registry()
    {
        static std::vector<TestCase> cases;
        return cases;
    }

    /** @brief Returns the failure count for the case currently running. */
    inline int& currentFailures()
    {
        static int failures = 0;
        return failures;
    }

    /** @brief Registers a case at static-initialisation time. */
    struct Registrar
    {
        Registrar(std::string name, std::function<void()> body)
        {
            registry().push_back(TestCase{std::move(name), std::move(body)});
        }
    };

    /** @brief Records a failure with its source location. */
    inline void reportFailure(const char* file, int line, const std::string& message)
    {
        ++currentFailures();
        std::cerr << "    FAIL " << file << ":" << line << "  " << message << "\n";
    }

    /** @brief Which of the registered cases one process runs. Every case is in exactly one shard. */
    struct Selection
    {
        std::size_t shard = 0;      ///< Zero-based.
        std::size_t shardCount = 1;
        std::string filter;         ///< Substring of the case name; empty selects all.
        bool list = false;          ///< Print the selected names instead of running them.
    };

    /**
     * @brief Reads `--shard=I/N` (one-based), `--filter=TEXT` and `--list`.
     * @return False when an argument is not understood: a typo that silently ran everything, or
     *         nothing, would be a pass that means less than it says.
     */
    inline bool parseSelection(int argc, char** argv, Selection& selection)
    {
        for (int index = 1; index < argc; ++index)
        {
            const std::string argument = argv[index];
            if (argument == "--list") { selection.list = true; continue; }
            if (argument.rfind("--filter=", 0) == 0) { selection.filter = argument.substr(9); continue; }
            unsigned shard = 0;
            unsigned count = 0;
            if (std::sscanf(argument.c_str(), "--shard=%u/%u", &shard, &count) == 2 && shard >= 1
                && shard <= count)
            {
                selection.shard = shard - 1;
                selection.shardCount = count;
                continue;
            }
            std::cerr << "unknown argument '" << argument
                      << "'; expected --shard=I/N, --filter=TEXT or --list\n";
            return false;
        }
        return true;
    }

    /** @brief Runs the selected cases; returns 0 when all pass and there was at least one. */
    inline int runAll(const Selection& selection = {})
    {
        int failedCases = 0;
        std::size_t ran = 0;
        for (std::size_t position = 0; position < registry().size(); ++position)
        {
            const TestCase& testCase = registry()[position];
            if (position % selection.shardCount != selection.shard) { continue; }
            if (testCase.name.find(selection.filter) == std::string::npos) { continue; }
            ++ran;
            if (selection.list) { std::cout << testCase.name << "\n"; continue; }
            currentFailures() = 0;
            std::cout << "  " << testCase.name << "\n";
            try
            {
                testCase.body();
            }
            catch (const std::exception& exception)
            {
                reportFailure(__FILE__, __LINE__, std::string{"threw: "} + exception.what());
            }
            catch (...)
            {
                reportFailure(__FILE__, __LINE__, "threw an unknown exception");
            }
            if (currentFailures() > 0) { ++failedCases; }
        }

        std::cout << "\n"
                  << ran - static_cast<std::size_t>(failedCases) << " passed, "
                  << failedCases << " failed, " << ran << " run, " << registry().size()
                  << " registered\n";
        if (ran == 0) { std::cerr << "no test case was selected\n"; return 1; }
        return failedCases == 0 ? 0 : 1;
    }
}

/** @brief Defines and registers a test case. */
#define CNA_STUDIO_TEST(name)                                                                      \
    static void name();                                                                            \
    static const ::CnaStudioTest::Registrar registrar_##name{#name, name};                         \
    static void name()

/** @brief Fails the current case unless @p condition holds. */
#define CNA_STUDIO_EXPECT(condition)                                                               \
    do {                                                                                           \
        if (!(condition))                                                                          \
        {                                                                                          \
            ::CnaStudioTest::reportFailure(__FILE__, __LINE__, "expected: " #condition);           \
        }                                                                                          \
    } while (false)

/**
 * @brief Fails the current case unless @p actual equals @p expected, printing both.
 *
 * The operands are **copied**, not bound to references. Binding `const auto&` to a subobject
 * reached through a temporary -- `evaluation.unmetRequired().front().subject`, say -- does not
 * extend anything's lifetime: the container dies at the end of the full expression and the
 * reference dangles. That reads as a perfectly ordinary assertion, passes under a normal build,
 * and is only ever found by a sanitizer. Copying costs nothing a test will notice and removes the
 * whole class of mistake.
 */
#define CNA_STUDIO_EXPECT_EQ(actual, expected)                                                     \
    do {                                                                                           \
        const auto actualValue = (actual);                                                         \
        const auto expectedValue = (expected);                                                     \
        if (!(actualValue == expectedValue))                                                       \
        {                                                                                          \
            std::ostringstream message;                                                            \
            message << #actual " == " #expected " -- got " << actualValue                          \
                    << ", expected " << expectedValue;                                             \
            ::CnaStudioTest::reportFailure(__FILE__, __LINE__, message.str());                     \
        }                                                                                          \
    } while (false)
