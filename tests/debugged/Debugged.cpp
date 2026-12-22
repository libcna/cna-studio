// SPDX-License-Identifier: MS-PL
//
// What DebugAdapterTests.cpp debugs. The tests find lines by the comments that end them.

#include <chrono>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>
#include <thread>

struct Place { float x = 1.5f, y = 2.5f; };

struct Walker
{
    float speed = 3.0f;
    Place at;
    int walk(int step)
    {
        const int twice = step * 2;
        at.x += speed;  // in walk
        return twice;
    }
};

int main(int argc, char** argv)
{
    const std::string what = argc > 1 ? argv[1] : "";
    Walker walker;
    int total = 0;
    std::printf("told: %s\n", what.c_str());
    std::fflush(stdout);
    for (int step = 1; step <= 3; ++step)
    {
        total += walker.walk(step);  // the call
    }
    if (what == "throw") { try { throw std::runtime_error{"thrown"}; } catch (const std::exception&) { total = 0; } }
    for (volatile bool on = what == "wait here"; on;)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds{5});  // waiting
    }
    if (what == "crash") { int* volatile nowhere = nullptr; *nowhere = total; }  // the crash
    return what == "seven" ? 7 : 0;
}
