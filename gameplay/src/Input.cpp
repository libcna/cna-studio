// SPDX-License-Identifier: MS-PL
#include "CNA/Gameplay/Input.hpp"

#include <algorithm>

namespace CNA::Gameplay
{
    using Studio::JsonValue;

    namespace
    {
        JsonValue namesToJson(const std::vector<std::string>& names)
        {
            JsonValue list = JsonValue::makeArray();
            for (const std::string& name : names) { list.append(JsonValue{name}); }
            return list;
        }
        std::vector<std::string> namesFromJson(const JsonValue& json)
        {
            std::vector<std::string> names;
            for (const JsonValue& name : json.getElements()) { names.push_back(name.asString()); }
            return names;
        }
        template <typename T>
        const T* named(const std::vector<T>& list, std::string_view name)
        {
            const auto found = std::ranges::find(list, name, &T::name);
            return found != list.end() ? &*found : nullptr;
        }
        bool anyDown(const InputSnapshot& state, const std::vector<std::string>& names)
        {
            return std::ranges::any_of(names, [&](const std::string& name) { return state.down.contains(name); });
        }
    }

    InputMap InputMap::defaults()
    {
        InputMap map;
        map.actions = {{"Jump", {"Space", "PadA"}}, {"Fire", {"MouseLeft", "LeftControl", "PadX"}}};
        map.axes = {{"MoveX", {"A", "Left", "PadDPadLeft"}, {"D", "Right", "PadDPadRight"}, {"PadLeftX"}},
                    {"MoveY", {"S", "Down", "PadDPadDown"}, {"W", "Up", "PadDPadUp"}, {"PadLeftY"}}};
        return map;
    }

    JsonValue InputMap::toJson() const
    {
        JsonValue root = JsonValue::makeObject();
        root.set("version", JsonValue{kFormatVersion});
        JsonValue actionList = JsonValue::makeArray();
        for (const ActionBinding& action : actions)
        {
            JsonValue entry = JsonValue::makeObject();
            entry.set("name", JsonValue{action.name});
            entry.set("buttons", namesToJson(action.buttons));
            actionList.append(std::move(entry));
        }
        root.set("actions", std::move(actionList));
        JsonValue axisList = JsonValue::makeArray();
        for (const AxisBinding& axis : axes)
        {
            JsonValue entry = JsonValue::makeObject();
            entry.set("name", JsonValue{axis.name});
            entry.set("negative", namesToJson(axis.negative));
            entry.set("positive", namesToJson(axis.positive));
            entry.set("axes", namesToJson(axis.axes));
            axisList.append(std::move(entry));
        }
        root.set("axes", std::move(axisList));
        return root;
    }

    std::string InputMap::loadFromJson(const JsonValue& json)
    {
        if (!json.isObject()) { return "the input map is not a JSON object"; }
        if (const int version = json["version"].asInt(0); version != kFormatVersion)
        {
            return "the input map has version " + std::to_string(version) + "; this program reads version "
                 + std::to_string(kFormatVersion);
        }
        InputMap read;
        for (const JsonValue& action : json["actions"].getElements())
        {
            read.actions.push_back({action["name"].asString(), namesFromJson(action["buttons"])});
        }
        for (const JsonValue& axis : json["axes"].getElements())
        {
            read.axes.push_back({axis["name"].asString(), namesFromJson(axis["negative"]),
                                 namesFromJson(axis["positive"]), namesFromJson(axis["axes"])});
        }
        *this = std::move(read);
        return {};
    }

    float Input::axis(std::string_view name) const
    {
        const AxisBinding* axis = named(map_.axes, name);
        if (axis == nullptr) { return 0.0f; }
        float value = (anyDown(current_, axis->positive) ? 1.0f : 0.0f) - (anyDown(current_, axis->negative) ? 1.0f : 0.0f);
        for (const std::string& source : axis->axes)
        {
            if (const auto found = current_.axes.find(source); found != current_.axes.end()) { value += found->second; }
        }
        return std::clamp(value, -1.0f, 1.0f);
    }

    bool Input::held(const InputSnapshot& state, std::string_view action) const
    {
        const ActionBinding* binding = named(map_.actions, action);
        return binding != nullptr && anyDown(state, binding->buttons);
    }
    bool Input::isDown(std::string_view action) const { return held(current_, action); }
    bool Input::wasPressed(std::string_view action) const { return held(current_, action) && !held(previous_, action); }
    bool Input::wasReleased(std::string_view action) const { return !held(current_, action) && held(previous_, action); }
    bool Input::isBound(std::string_view name) const
    {
        return named(map_.actions, name) != nullptr || named(map_.axes, name) != nullptr;
    }

    void Input::update(InputSnapshot snapshot)
    {
        previous_ = std::move(current_);
        current_ = std::move(snapshot);
    }
}
