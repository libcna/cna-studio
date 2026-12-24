// SPDX-License-Identifier: MS-PL
#include "CNA/Studio/Scene/EntityArchetypes.hpp"

#include "CNA/Studio/Scene/BuiltinComponents.hpp"
#include "CNA/Studio/Scene/SceneTransform.hpp"

#include <algorithm>

namespace CNA::Studio
{
    const std::vector<StudioEntityArchetype>& studioEntityArchetypes()
    {
        // Empty first, because it is the one that is always the right answer -- a user who wants
        // something this list does not offer builds it from an empty and the Add Component menu,
        // and that path must not be the one they have to hunt for.
        //
        // Then the kinds the built-in registry describes and the editor can already show
        // something of: a camera and a light each get a badge, a light gets its aim drawn too, and
        // the two renderers have an asset slot the Content Browser can fill. `CNA.Tilemap`,
        // `CNA.SpriteAnimation`, `CNA.Tags`, `CNA.Layer` and `CNA.AudioListener` are components a
        // user adds *to* something rather than kinds of thing, so they are not rows here.
        namespace Ids = BuiltinComponentIds;
        using Preset = StudioEntityArchetype::Preset;
        const auto size = [](float width, float height) { return Preset{Ids::kUiElement, "size", PropertyValue{StudioVector2{width, height}}}; };
        const auto color = [](StudioColor value) { return Preset{Ids::kUiImage, "color", PropertyValue{value}}; };
        const auto words = [](const char* text) { return Preset{Ids::kText, "text", PropertyValue{std::string{text}}}; };
        const auto choice = [](const char* name) { return PropertyValue{PropertyValue::EnumValue{name}}; };
        static const std::vector<StudioEntityArchetype> kArchetypes = {
            {"empty", "Entity", {}, {}},
            {"camera", "Camera", {BuiltinComponentIds::kCamera}, {}},
            // Named "Directional Light" rather than "Light": `CNA.Light`'s `kind` defaults to
            // Directional, and a row called Light that always made one kind would be a row whose
            // name is a promise the other two kinds break (`plan.md` STUDIO-20001).
            {"light.directional", "Directional Light", {BuiltinComponentIds::kLight}, {}},
            // The other two kinds of the same component (`plan.md` STUDIO-20002, STUDIO-20003).
            // A preset rather than a component of their own, because `CNA.Light` is what the
            // runtime reads and three components mapping onto one would be three ways to write
            // the same scene file.
            {"light.point", "Point Light", {BuiltinComponentIds::kLight},
             {{BuiltinComponentIds::kLight, "kind",
               PropertyValue{PropertyValue::EnumValue{"Point"}}}}},
            {"light.spot", "Spot Light", {BuiltinComponentIds::kLight},
             {{BuiltinComponentIds::kLight, "kind",
               PropertyValue{PropertyValue::EnumValue{"Spot"}}}}},
            {"sprite", "Sprite", {BuiltinComponentIds::kSpriteRenderer}, {}},
            {"text", "Text", {BuiltinComponentIds::kText}, {}},
            {"text.screen", "Text on Screen", {BuiltinComponentIds::kText, BuiltinComponentIds::kOnScreen}, {}},
            {"mesh.box", "Cube", {BuiltinComponentIds::kMeshRenderer}, {}},
            {"mesh.sphere", "Sphere", {BuiltinComponentIds::kMeshRenderer},
             {{BuiltinComponentIds::kMeshRenderer, "shape", PropertyValue{PropertyValue::EnumValue{"Sphere"}}}}},
            {"mesh.cylinder", "Cylinder", {BuiltinComponentIds::kMeshRenderer},
             {{BuiltinComponentIds::kMeshRenderer, "shape", PropertyValue{PropertyValue::EnumValue{"Cylinder"}}}}},
            // A floor lies under everything and has nothing to cast a shadow on. What falls lands on it.
            {"mesh.plane", "Floor", {BuiltinComponentIds::kMeshRenderer, BuiltinComponentIds::kBoxCollider},
             {{BuiltinComponentIds::kBoxCollider, "size", PropertyValue{StudioVector3{1.0f, 0.1f, 1.0f}}},
              {BuiltinComponentIds::kBoxCollider, "center", PropertyValue{StudioVector3{0.0f, -0.05f, 0.0f}}},
              {BuiltinComponentIds::kMeshRenderer, "shape", PropertyValue{PropertyValue::EnumValue{"Plane"}}},
              {BuiltinComponentIds::kMeshRenderer, "castShadows", PropertyValue{false}}}},
            {"model", "Model", {BuiltinComponentIds::kModelRenderer}, {}},
            {"audio", "Audio Source", {BuiltinComponentIds::kAudioSource}, {}},
            // What menus are made of. Each is one entity, so that its picture, its words and what it does are found together.
            {"ui.panel", "Panel", {Ids::kUiElement, Ids::kUiImage}, {size(400, 300), color({25, 30, 42, 230})}},
            {"ui.menu", "Menu", {Ids::kUiElement, Ids::kUiImage, Ids::kUiLayout},
             {size(320, 360), color({25, 30, 42, 230}), {Ids::kUiLayout, "gather", choice("Middle")}, {Ids::kUiLayout, "padding", PropertyValue{StudioVector2{20.0f, 20.0f}}}}},
            {"ui.button", "Button", {Ids::kUiElement, Ids::kUiImage, Ids::kUiButton, Ids::kText},
             {size(240, 50), color({60, 78, 112, 255}), words("Button"), {Ids::kText, "alignment", choice("Center")}, {Ids::kText, "origin", choice("Middle")}}},
            {"ui.label", "Label", {Ids::kUiElement, Ids::kText},
             {size(240, 40), words("Label"), {Ids::kText, "alignment", choice("Center")}, {Ids::kText, "origin", choice("Middle")}}},
            {"ui.image", "Image", {Ids::kUiElement, Ids::kUiImage}, {size(128, 128)}},
            {"ui.toggle", "Toggle", {Ids::kUiElement, Ids::kUiToggle, Ids::kText}, {size(240, 32), words("Toggle"), {Ids::kText, "origin", choice("Middle")}}},
            {"ui.slider", "Slider", {Ids::kUiElement, Ids::kUiSlider}, {size(240, 28)}},
            {"ui.progress", "Progress Bar", {Ids::kUiElement, Ids::kUiProgress}, {size(240, 20)}},
            {"ui.input", "Text Input", {Ids::kUiElement, Ids::kUiImage, Ids::kUiTextInput, Ids::kText},
             {size(280, 44), color({25, 30, 42, 255}), words("Write here"), {Ids::kText, "origin", choice("Middle")}}},
        };
        return kArchetypes;
    }

    const StudioEntityArchetype* studioFindEntityArchetype(std::string_view id)
    {
        const std::vector<StudioEntityArchetype>& all = studioEntityArchetypes();
        const auto found = std::find_if(all.begin(), all.end(),
            [id](const StudioEntityArchetype& archetype) { return archetype.id == id; });
        return found == all.end() ? nullptr : &*found;
    }

    StudioEntity studioMakeArchetypeEntity(const StudioEntityArchetype& archetype,
                                           const ComponentRegistry& registry)
    {
        StudioEntity entity{Uuid::generate(), archetype.name};

        const auto add = [&](std::string_view typeId) {
            const ComponentDescriptor* descriptor = registry.find(typeId);
            if (descriptor == nullptr) { return; }

            StudioComponent component{std::string{typeId}};
            component.applyDefaults(*descriptor);
            entity.addComponent(std::move(component));
        };

        // The transform first and always: an entity with no transform has no position, cannot be
        // picked in the viewport and cannot be a parent that means anything.
        add(BuiltinComponentIds::kTransform);
        for (const std::string& typeId : archetype.components) { add(typeId); }

        // Then the handful of values that distinguish this kind from its neighbours, applied over
        // the defaults rather than instead of them: a preset says what makes a point light a point
        // light and leaves its colour, intensity and range to the descriptor.
        for (const StudioEntityArchetype::Preset& preset : archetype.presets)
        {
            StudioComponent* target = entity.findComponent(preset.component);
            if (target == nullptr) { continue; }
            target->setProperty(preset.property, preset.value);
        }

        return entity;
    }

    void studioPrepareFor3D(StudioEntity& entity)
    {
        StudioComponent* transform = entity.findComponent(BuiltinComponentIds::kTransform);
        if (transform == nullptr) { return; }
        if (StudioComponent* camera = entity.findComponent(BuiltinComponentIds::kCamera))
        {
            camera->setProperty("projection", PropertyValue::EnumValue{"Perspective"});
            transform->setProperty("rotation", quaternionFromEulerDegrees({-26.0f, 0.0f, 0.0f}));
        }
        else if (StudioComponent* text = entity.findComponent(BuiltinComponentIds::kText);
                 text != nullptr && entity.findComponent(BuiltinComponentIds::kOnScreen) == nullptr && entity.findComponent(BuiltinComponentIds::kUiElement) == nullptr)
        {
            text->setProperty("size", PropertyValue{0.5f});  // Half a metre, not 24.
        }
        else if (entity.findComponent(BuiltinComponentIds::kLight) != nullptr)
        {
            transform->setProperty("rotation", quaternionFromEulerDegrees({-50.0f, 35.0f, 0.0f}));
        }
    }
}
