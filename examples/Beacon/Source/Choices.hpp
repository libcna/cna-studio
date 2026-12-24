// SPDX-License-Identifier: MS-PL
#pragma once

#include "CNA/Gameplay/Ui.hpp"
#include "CNA/Gameplay/World.hpp"

/**
 * @brief The elements of the settings are called after the settings they show: "volume.Music", "shake", "player".
 *        The menu and the pause use the same.
 */
inline void showSettings(CNA::Gameplay::World& world)
{
    using namespace CNA::Gameplay;
    const Progress& settings = world.settings();
    for (Entity* entity : world.entities())
    {
        const std::string& name = entity->name();
        if (UiSlider* slider = entity->get<UiSlider>()) { slider->value = static_cast<float>(settings.number(name, slider->value)); }
        if (UiToggle* toggle = entity->get<UiToggle>()) { toggle->on = settings.flag(name, toggle->on); }
        if (UiTextInput* text = entity->get<UiTextInput>()) { text->value = settings.text(name, text->value); }
    }
}

inline void takeSetting(CNA::Gameplay::World& world, CNA::Gameplay::Entity& element)
{
    using namespace CNA::Gameplay;
    Progress& settings = world.settings();
    if (const UiSlider* slider = element.get<UiSlider>()) { settings.set(element.name(), static_cast<double>(slider->value)); }
    if (const UiToggle* toggle = element.get<UiToggle>()) { settings.set(element.name(), toggle->on); }
    if (const UiTextInput* text = element.get<UiTextInput>()) { settings.set(element.name(), text->value); }
}

inline void setText(CNA::Gameplay::World& world, const char* name, const std::string& words)
{
    if (CNA::Gameplay::Entity* entity = world.find(name)) { entity->get<CNA::Gameplay::Text>()->text = words; }
}
