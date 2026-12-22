// SPDX-License-Identifier: MS-PL
#pragma once

#include <optional>
#include <utility>

namespace CNA::Studio::Editor
{
    /**
     * @brief What happens to the window and CNA does not pass on. Seen in SDL's queue, before CNA sees it.
     *
     * The close button: CNA ends the game as soon as it is pressed, before anything of the game runs again,
     * as XNA did. An editor has to ask about unsaved work first, so that request is taken out of the queue.
     * A signal to end the process is no request, and ends it as ever.
     *
     * The place of a drop: while a file is dragged by another program, that one has the pointer, and CNA
     * and CNAUI know only where it was before.
     */
    class WindowEvents
    {
    public:
        WindowEvents();
        ~WindowEvents();
        WindowEvents(const WindowEvents&) = delete;
        WindowEvents& operator=(const WindowEvents&) = delete;

        /** @return Whether the close button was pressed since the last call. */
        [[nodiscard]] bool takeClose();
        /** @return Where in the window something was dropped since the last call. */
        [[nodiscard]] std::optional<std::pair<int, int>> takeDrop();
        /** @brief Brings the editor to the front and gives it the keyboard, as far as the desktop lets it. */
        void raise();
    };
}
