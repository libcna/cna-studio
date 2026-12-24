// SPDX-License-Identifier: MS-PL
#include "Menu.hpp"

#include "Choices.hpp"

#include <algorithm>

using namespace CNA::Gameplay;

CNA_GAMEPLAY_COMPONENT(Menu, "Ember.Menu")

void Menu::onStart()
{
    showSettings(world());
    Entity* go = world().find("Continue");
    const bool saved = world().progress().isSaved();
    go->setEnabled(saved);
    if (saved) { world().ui().focus(go); }
}

void Menu::showSettingsPanel(bool shown)
{
    world().find("Main")->setEnabled(!shown);
    world().find("Settings Panel")->setEnabled(shown);
}

void Menu::onUi(const UiEvent& event)
{
    const std::string& name = event.element.name();
    if (event.kind == UiEvent::Kind::Changed) { takeSetting(world(), event.element); return; }
    Progress& progress = world().progress();
    if (name == "New")
    {
        progress.clear();
        progress.set("lives", 3);
        progress.set("scene", "Scenes/Level1.cnascene");
        world().loadScene("Scenes/Level1.cnascene", 0.4f);
    }
    if (name == "Continue")
    {
        if (const std::string why = progress.load(); !why.empty()) { log("The saved game was not read: " + why); return; }
        progress.set("lives", std::max(progress.integer("lives"), 3));
        world().loadScene(progress.text("scene", "Scenes/Level1.cnascene"), 0.4f);
    }
    if (name == "Settings") { showSettingsPanel(true); }
    if (name == "Back")
    {
        if (const std::string why = world().settings().save(); !why.empty()) { log("The settings were not saved: " + why); }
        showSettingsPanel(false);
    }
    if (name == "Quit") { world().quit(); }
}
