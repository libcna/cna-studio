// SPDX-License-Identifier: MS-PL
#include "Ending.hpp"

#include "Choices.hpp"

using namespace CNA::Gameplay;

CNA_GAMEPLAY_COMPONENT(Ending, "Ember.Ending")

void Ending::onStart()
{
    // Who still jumps on the last step would leave before having read a word.
    world().find("Leave")->get<UiButton>()->interactable = false;

    Progress& settings = world().settings();
    const int sparks = world().progress().integer("sparks"), best = settings.integer("best");
    const std::string name = settings.text("player");
    std::string words = (name.empty() ? "You" : name) + " brought " + std::to_string(sparks) + " sparks out of the dark.\n";
    words += sparks > best ? "That is more than ever before." : "The most so far were " + std::to_string(best) + ".";
    setText(world(), "Words", words);
    if (sparks > best) { settings.set("best", sparks); (void)settings.save(); }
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
