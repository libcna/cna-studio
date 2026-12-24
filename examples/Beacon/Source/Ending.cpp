// SPDX-License-Identifier: MS-PL
#include "Ending.hpp"

#include "Choices.hpp"

#include <cmath>

using namespace CNA::Gameplay;

CNA_GAMEPLAY_COMPONENT(Ending, "Beacon.Ending")

void Ending::onStart()
{
    // Who still holds a key from before would leave without having read a word.
    world().find("Leave")->get<UiButton>()->interactable = false;
    const int minutes = static_cast<int>(std::lround(world().progress().number("time") / 60.0));
    setText(world(), "Words", "The ships find their way home, and the keeper hums again.\n" + (minutes < 2 ? std::string{"It took you hardly a minute."} : "It took you " + std::to_string(minutes) + " minutes."));
    world().progress().erase();
}

void Ending::onUpdate(float elapsed)
{
    const bool before = shown_ > 1.5f;
    shown_ += elapsed;
    if (before || shown_ <= 1.5f) { return; }
    Entity* leave = world().find("Leave");
    leave->get<UiButton>()->interactable = true;
    world().ui().focus(leave);
}

void Ending::onUi(const UiEvent& event)
{
    if (event.kind == UiEvent::Kind::Clicked && event.element.name() == "Leave") { world().loadScene("Scenes/Menu.cnascene", 0.5f); }
}
