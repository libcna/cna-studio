// SPDX-License-Identifier: MS-PL
#include "Hud.hpp"

#include "Choices.hpp"

#include <algorithm>

using namespace CNA::Gameplay;

CNA_GAMEPLAY_COMPONENT(Hud, "Ember.Hud")

void Hud::describe(ComponentType<Hud>& type) { type.field("title", &Hud::title); }

Entity* Hud::part(const char* name) const
{
    for (Entity* child : entity().children()) { if (child->name() == name) { return child; } }
    return nullptr;
}

void Hud::onStart()
{
    showSettings(world());
    // Begun from the editor, a level has no menu before it.
    if (!world().progress().has("lives")) { world().progress().set("lives", 3); }
}

void Hud::onUpdate(float elapsed)
{
    const Progress& progress = world().progress();
    const int lives = progress.integer("lives");
    for (int i = 0; i < 3; ++i)
    {
        if (Entity* heart = world().find("Heart " + std::to_string(i + 1))) { heart->get<UiImage>()->color = i < lives ? Color{255, 255, 255, 255} : Color{60, 56, 70, 160}; }
    }
    setText(world(), "Score", "Sparks " + std::to_string(progress.integer("sparks")));

    shown_ += elapsed;
    if (Entity* name = part("Title")) { name->get<Text>()->color.a = static_cast<std::uint8_t>(std::clamp((3.0f - shown_) * 255.0f, 0.0f, 255.0f)); }

    if (lives <= 0)
    {
        over_ += elapsed;
        if (over_ > 1.0f && !part("Lost")->isEnabled()) { part("Lost")->setEnabled(true); world().setTimeScale(0.0f); }
    }
    else if (input().wasPressed("Pause")) { pause(world().timeScale() > 0.0f); }
}

void Hud::pause(bool paused)
{
    part("Pause")->setEnabled(paused);
    world().setTimeScale(paused ? 0.0f : 1.0f);
    if (!paused) { (void)world().settings().save(); }
}

void Hud::onUi(const UiEvent& event)
{
    const std::string& name = event.element.name();
    if (event.kind == UiEvent::Kind::Changed) { takeSetting(world(), event.element); return; }
    if (name == "Resume") { pause(false); }
    if (name == "Leave" || name == "Again") { (void)world().settings().save(); }
    if (name == "Leave") { world().loadScene("Scenes/Menu.cnascene", 0.3f); }
    if (name == "Again")
    {
        Progress& progress = world().progress();
        progress.set("lives", 3);
        progress.set("sparks", progress.integer("sparksBefore"));
        world().loadScene(progress.text("scene", "Scenes/Level1.cnascene"), 0.3f);
    }
}
