// SPDX-License-Identifier: MS-PL
#pragma once

#include <cstdint>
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
        /** @return How often a key went down, not counting what a held key repeats. CNAUI does not tell the two apart. */
        [[nodiscard]] static std::uint64_t keyPresses();
        /**
         * @brief How much larger than its pixels say everything has to be, as the screen's settings have it.
         *
         * CNA tells how many pixels a unit of the window has, which with X11 is always one. That the desktop
         * is set to 200 % it does not tell.
         */
        [[nodiscard]] static double screenScale();
        /**
         * @brief Asks for a window that counts in the screen's pixels under Wayland too. Before there is one.
         *
         * Else the desktop enlarges the finished picture, which has the right size and is blurred.
         */
        static void countInPixels();
        /** @brief Makes the editor's window that much larger, as far as the screen has room. */
        static void grow(double times);
        /** @brief Brings the editor to the front and gives it the keyboard, as far as the desktop lets it. */
        void raise();
    };
}
