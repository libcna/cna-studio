// SPDX-License-Identifier: MS-PL
#include "WindowEvents.hpp"

#include <algorithm>
#include <cmath>
#include <mutex>

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_video.h>

namespace CNA::Studio::Editor
{
    namespace
    {
        // SDL may ask from any thread.
        std::mutex mutex;
        bool closing = false;
        std::optional<std::pair<int, int>> dropped;
        std::uint64_t presses = 0;

        SDL_Window* editorWindow()
        {
            int count = 0;
            SDL_Window** windows = SDL_GetWindows(&count);
            SDL_Window* found = nullptr;
            for (int i = 0; i < count && found == nullptr; ++i) { if (SDL_GetWindowParent(windows[i]) == nullptr) { found = windows[i]; } }
            SDL_free(windows);
            return found;
        }

        bool SDLCALL look(void*, SDL_Event* event)
        {
            const std::lock_guard lock{mutex};
            if (event->type == SDL_EVENT_DROP_FILE) { dropped = {static_cast<int>(event->drop.x), static_cast<int>(event->drop.y)}; }
            if (event->type == SDL_EVENT_KEY_DOWN && !event->key.repeat) { ++presses; }
            if (event->type != SDL_EVENT_WINDOW_CLOSE_REQUESTED) { return true; }
            closing = true;
            return false;
        }
    }

    WindowEvents::WindowEvents()
    {
        // Else SDL adds an event of its own that says to quit.
        SDL_SetHint(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE, "0");
        SDL_SetEventFilter(look, nullptr);
    }
    WindowEvents::~WindowEvents()
    {
        SDL_SetEventFilter(nullptr, nullptr);
        SDL_ResetHint(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE);
        (void)takeClose();
        (void)takeDrop();
    }
    bool WindowEvents::takeClose()
    {
        const std::lock_guard lock{mutex};
        return std::exchange(closing, false);
    }
    std::optional<std::pair<int, int>> WindowEvents::takeDrop()
    {
        const std::lock_guard lock{mutex};
        return std::exchange(dropped, std::nullopt);
    }

    std::uint64_t WindowEvents::keyPresses()
    {
        const std::lock_guard lock{mutex};
        return presses;
    }

    double WindowEvents::screenScale()
    {
        SDL_Window* window = editorWindow();
        const float whole = window != nullptr ? SDL_GetWindowDisplayScale(window) : 0.0f, pixels = window != nullptr ? SDL_GetWindowPixelDensity(window) : 0.0f;
        if (!(whole > 0.0f) || !(pixels > 0.0f)) { return 1.0; }
        // Steps of a quarter, as desktops offer them; what lies between makes blurred letters.
        return std::clamp(std::round(whole / pixels * 4.0) / 4.0, 1.0, 4.0);
    }

    void WindowEvents::countInPixels() { SDL_SetHint(SDL_HINT_VIDEO_WAYLAND_SCALE_TO_DISPLAY, "1"); }

    void WindowEvents::grow(double times)
    {
        SDL_Window* window = editorWindow();
        SDL_Rect room;
        int width = 0, height = 0;
        if (window == nullptr || times <= 1.0 || !SDL_GetWindowSize(window, &width, &height) || !SDL_GetDisplayUsableBounds(SDL_GetDisplayForWindow(window), &room)) { return; }
        const auto larger = [times](int size, int most) { return std::max(size, std::min(static_cast<int>(size * times), most)); };
        SDL_SetWindowSize(window, larger(width, room.w), larger(height, room.h));
        SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    }

    void WindowEvents::raise()
    {
        if (SDL_Window* window = editorWindow()) { SDL_RaiseWindow(window); }
    }
}
