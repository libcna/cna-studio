// SPDX-License-Identifier: MS-PL
#include "CNA/Gameplay/Input.hpp"

#include <algorithm>
#include <cmath>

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
            const bool less = source.starts_with('-');
            if (const auto found = current_.axes.find(std::string_view{source}.substr(less ? 1 : 0)); found != current_.axes.end()) { value += less ? -found->second : found->second; }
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

    namespace
    {
        /** @return Null for a name that is not bound. */
        std::vector<std::string>* keysIn(InputMap& map, std::string_view name)
        {
            if (const auto action = std::ranges::find(map.actions, name, &ActionBinding::name); action != map.actions.end()) { return &action->buttons; }
            if (name.empty() || (name.back() != '+' && name.back() != '-')) { return nullptr; }
            const auto axis = std::ranges::find(map.axes, name.substr(0, name.size() - 1), &AxisBinding::name);
            return axis == map.axes.end() ? nullptr : name.back() == '+' ? &axis->positive : &axis->negative;
        }
    }

    std::vector<std::string> Input::keysOf(std::string_view name) const
    {
        const std::vector<std::string>* keys = keysIn(const_cast<InputMap&>(map_), name);
        return keys != nullptr ? *keys : std::vector<std::string>{};
    }

    bool Input::rebind(std::string_view name, std::vector<std::string> keys)
    {
        std::vector<std::string>* bound = keysIn(map_, name);
        if (bound == nullptr) { return false; }
        *bound = std::move(keys);
        return true;
    }

    std::string Input::pressedKey() const
    {
        const auto fresh = std::ranges::find_if(raw_.down, [this](const std::string& name) { return !rawBefore_.down.contains(name); });
        return fresh != raw_.down.end() ? *fresh : std::string{};
    }

    namespace
    {
        constexpr float kPulled = 0.33f;  ///< From here on a trigger is down.
        constexpr float kPushed = 0.3f;   ///< And a stick is used.
        constexpr float kNudged = 3.0f;   ///< In pixels: more than this in one frame, and the mouse is.
    }

    void Input::update(InputSnapshot snapshot)
    {
        previous_ = std::move(current_);
        rawBefore_ = std::move(raw_);
        raw_ = std::move(snapshot);
        for (const char* trigger : {"PadLeftTrigger", "PadRightTrigger"})
        {
            if (const auto found = raw_.axes.find(trigger); found != raw_.axes.end() && found->second > kPulled) { raw_.down.emplace(trigger); }
        }
        // What was used last. A stick that rests is never quite still, and a hand on the table moves the mouse a little.
        const auto ofPad = [](const std::string& name) { return name.starts_with("Pad"); };
        const bool pad = std::ranges::any_of(raw_.down, ofPad) || std::ranges::any_of(raw_.axes, [](const auto& axis) { return std::fabs(axis.second) > kPushed; });
        const Vector2 went = hold_ ? raw_.moved : raw_.pointer - rawBefore_.pointer;
        if (pad) { byGamepad_ = true; }
        else if (!raw_.down.empty() || raw_.wheel != 0.0f || std::fabs(went.x) + std::fabs(went.y) > kNudged) { byGamepad_ = false; }
        current_ = raw_;
        std::erase_if(swallowed_, [&](const std::string& name) { return !raw_.down.contains(name); });
        for (const std::string& name : swallowed_) { current_.down.erase(name); }
    }

    void Input::swallow(std::string_view name)
    {
        if (!raw_.down.contains(name)) { return; }
        swallowed_.emplace(name);
        current_.down.erase(std::string{name});
    }

    void Input::swallowKeys()
    {
        for (const std::string& name : raw_.down) { if (!name.starts_with("Mouse")) { swallow(name); } }
    }
}
