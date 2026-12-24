// SPDX-License-Identifier: MS-PL
#include "Hud.hpp"

#include "Choices.hpp"
#include "Explorer.hpp"
#include "Story.hpp"
#include "Usable.hpp"

#include <utility>

using namespace CNA::Gameplay;

CNA_GAMEPLAY_COMPONENT(Hud, "Beacon.Hud")

void Hud::onStart()
{
    showSettings(world());
    showJumpKey();
}

void Hud::say(std::string who, std::vector<std::string> lines)
{
    who_ = std::move(who);
    lines_ = std::move(lines);
    quiet_ = 0.2f;
    showLine();
}

void Hud::showLine()
{
    world().find("Talk")->setEnabled(!lines_.empty());
    if (lines_.empty()) { return; }
    setText(world(), "Said", who_ + ": " + lines_.front());
    world().each<Explorer>([](const Explorer& explorer) { explorer.playSound("Talk Sound"); });
}

void Hud::onUpdate(float elapsed)
{
    const bool paused = world().timeScale() == 0.0f;
    if (listening_) { listenForKey(); }
    else if (input().wasPressed("Pause")) { pause(!paused); return; }
    input().holdPointer(!paused);
    if (paused) { return; }

    Progress& story = world().progress();
    story.set("time", story.number("time") + elapsed);
    if (quiet_ > 0.0f) { quiet_ -= elapsed; }
    else if (!lines_.empty() && (input().wasPressed("Use") || input().wasPressed("Jump")))
    {
        lines_.erase(lines_.begin());
        quiet_ = 0.2f;
        showLine();
    }

    const int found = cellsFound(world());
    for (int i = 0; i < 3; ++i)
    {
        if (Entity* cell = world().find("Cell " + std::to_string(i + 1))) { cell->get<UiImage>()->color = i < found ? Color{255, 255, 255, 255} : Color{40, 60, 70, 130}; }
    }
    setText(world(), "Goal", nextGoal(world()));
    std::string prompt;
    if (!isTalking()) { world().each<Explorer>([&](const Explorer& explorer) { if (const Usable* usable = explorer.within()) { prompt = usable->prompt; } }); }
    const std::vector<std::string> keys = input().keysOf("Use");
    setText(world(), "Prompt", prompt.empty() || keys.empty() ? prompt : keys.front() + "   " + prompt);
}

void Hud::pause(bool paused)
{
    world().find("Pause")->setEnabled(paused);
    world().setTimeScale(paused ? 0.0f : 1.0f);
    input().holdPointer(!paused);
    if (!paused) { (void)world().settings().save(); }
}

void Hud::showJumpKey()
{
    const std::vector<std::string> keys = input().keysOf("Jump");
    setText(world(), "Jump Key", listening_ ? "Press a key" : "Jump: " + (keys.empty() ? std::string{"nothing"} : keys.front()));
}

void Hud::listenForKey()
{
    if (std::exchange(asked_, false)) { return; }
    const std::string key = input().pressedKey();
    if (key.empty()) { return; }
    // Escape changes nothing. The gamepad keeps its button.
    if (key != "Escape" && !world().rebind("Jump", {key, "PadA"})) { log("Jump has no keys in Settings/Input.json"); }
    listening_ = false;
    Entity* button = world().find("Jump Key");
    button->get<UiButton>()->interactable = true;
    world().ui().focus(button);
    showJumpKey();
}

void Hud::onUi(const UiEvent& event)
{
    const std::string& name = event.element.name();
    if (event.kind == UiEvent::Kind::Changed) { takeSetting(world(), event.element); return; }
    if (event.kind != UiEvent::Kind::Clicked) { return; }
    if (name == "Resume") { pause(false); }
    if (name == "Jump Key")
    {
        listening_ = asked_ = true;
        event.element.get<UiButton>()->interactable = false;  // The key is for us, not for the button.
        showJumpKey();
    }
    if (name == "Leave")
    {
        (void)world().settings().save();
        (void)world().progress().save();
        world().loadScene("Scenes/Menu.cnascene", 0.3f);
    }
}
