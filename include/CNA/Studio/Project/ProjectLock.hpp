// SPDX-License-Identifier: MS-PL
#pragma once

/**
 * @file CNA/Studio/Project/ProjectLock.hpp
 * @brief Knowing that a project is already open in another Studio.
 *
 * Two editors on one project overwrite each other's scenes and each other's recovery snapshots, and
 * the second takes the first one's snapshot for work a crash left behind.
 */

#include <cstdint>
#include <string>

namespace CNA::Studio
{
    /**
     * @brief Holds a project for this process, as long as it runs.
     *
     * The operating system ends the hold together with the process, however that ends, so a crash
     * leaves nothing to clean up. The file is in the user's state directory: it does not appear in the
     * project, and somebody else's Studio on another machine is not seen.
     */
    class ProjectLock
    {
    public:
        ProjectLock() = default;
        ~ProjectLock() { release(); }
        ProjectLock(const ProjectLock&) = delete;
        ProjectLock& operator=(const ProjectLock&) = delete;

        /**
         * @brief Lets go of what was held and holds @p projectFile.
         * @return False when another process has it. Where that cannot be known, true.
         */
        bool take(const std::string& projectFile);
        void release();

        /** @brief Whether the last take() found another process. */
        [[nodiscard]] bool isHeldElsewhere() const { return elsewhere_; }
        /** @brief That process's number, or 0 when it is not known. */
        [[nodiscard]] std::int64_t otherProcess() const { return other_; }

    private:
        std::intptr_t file_ = -1;
        bool elsewhere_ = false;
        std::int64_t other_ = 0;
    };
}
