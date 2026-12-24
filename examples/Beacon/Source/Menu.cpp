// SPDX-License-Identifier: MS-PL
#include "Menu.hpp"

#include "CNA/Gameplay/Ui.hpp"
#include "CNA/Gameplay/World.hpp"

using namespace CNA::Gameplay;

CNA_GAMEPLAY_COMPONENT(Menu, "Beacon.Menu")

void Menu::onStart()
{
    Entity* go = world().find("Continue");
    const bool saved = world().progress().isSaved();
    go->setEnabled(saved);
    if (saved) { world().ui().focus(go); }
}

void Menu::onUi(const UiEvent& event)
{
    if (event.kind != UiEvent::Kind::Clicked) { return; }
    const std::string& name = event.element.name();
    Progress& progress = world().progress();
    if (name == "New")
    {
        progress.clear();
        world().loadScene("Scenes/Island.cnascene", 0.5f);
    }
    if (name == "Continue")
    {
        if (const std::string why = progress.load(); !why.empty()) { log("The saved game was not read: " + why); return; }
        world().loadScene(progress.text("scene", "Scenes/Island.cnascene"), 0.5f);
    }
    if (name == "Quit") { world().quit(); }
}
