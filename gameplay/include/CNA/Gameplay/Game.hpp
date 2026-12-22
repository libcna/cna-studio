// SPDX-License-Identifier: MS-PL
#pragma once

#include "CNA/Gameplay/ComponentType.hpp"

/**
 * @file
 * @brief The entry point of a game. Studio generates the `main` that calls it.
 */
namespace CNA::Gameplay
{
    /**
     * @brief Runs a project: the startup scene, or what the command line asks for.
     *
     * Studio starts the same executable that is shipped, with `--studio-port`. `--help` lists the
     * options. Returns the process's exit code: 0 for a normal end, 2 for a wrong command line, 3 for
     * a project or scene that cannot be loaded, 4 for a renderer or window that cannot be had, 5 for
     * an exception, 6 for a screenshot that could not be written.
     */
    int runGame(std::shared_ptr<const ComponentTypes> types, int argc, char** argv);
}
