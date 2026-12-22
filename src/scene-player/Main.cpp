// SPDX-License-Identifier: MS-PL
//
// cna-scene-player -- plays a project that has scenes and no code of its own: one of Studio 1.0. It
// is what every game is, without any behaviours; a component it does not know is reported and skipped.
#include <memory>

#include "CNA/Gameplay/Game.hpp"

int main(int argc, char** argv)
{
    using CNA::Gameplay::ComponentTypes;
    return CNA::Gameplay::runGame(std::make_shared<ComponentTypes>(ComponentTypes::withRegistered()), argc, argv);
}
