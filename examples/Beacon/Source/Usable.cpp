// SPDX-License-Identifier: MS-PL
#include "Usable.hpp"

using namespace CNA::Gameplay;

CNA_GAMEPLAY_COMPONENT(Usable, "Beacon.Usable")

void Usable::describe(ComponentType<Usable>& type)
{
    type.field("prompt", &Usable::prompt).tooltip("What the player reads when it is near enough");
    type.field("reach", &Usable::reach).range(0.5f, 10.0f);
}
