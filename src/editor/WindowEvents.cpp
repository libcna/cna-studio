// SPDX-License-Identifier: MS-PL
#include "WindowEvents.hpp"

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

        bool SDLCALL look(void*, SDL_Event* event)
        {
            const std::lock_guard lock{mutex};
            if (event->type == SDL_EVENT_DROP_FILE) { dropped = {static_cast<int>(event->drop.x), static_cast<int>(event->drop.y)}; }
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

    void WindowEvents::raise()
    {
        int count = 0;
        SDL_Window** windows = SDL_GetWindows(&count);
        for (int i = 0; i < count; ++i) { if (SDL_GetWindowParent(windows[i]) == nullptr) { SDL_RaiseWindow(windows[i]); break; } }
        SDL_free(windows);
    }
}
