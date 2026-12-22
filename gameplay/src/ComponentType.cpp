// SPDX-License-Identifier: MS-PL
#include "CNA/Gameplay/ComponentType.hpp"

#include "CNA/Gameplay/Components.hpp"

#include <algorithm>
#include <cctype>

namespace CNA::Gameplay
{
    namespace
    {
        // A function's static, so that it exists before the first registration in any file.
        std::vector<ComponentTypes::Registration>& registrations()
        {
            static std::vector<ComponentTypes::Registration> list;
            return list;
        }
    }

    std::string displayNameFor(std::string_view identifier)
    {
        std::string text;
        for (std::size_t i = 0; i < identifier.size(); ++i)
        {
            const auto c = static_cast<unsigned char>(identifier[i]);
            if (c == '_') { continue; }
            const bool wordStart = i > 0 && std::isupper(c) != 0
                && (std::islower(static_cast<unsigned char>(identifier[i - 1])) != 0
                    || (i + 1 < identifier.size() && std::islower(static_cast<unsigned char>(identifier[i + 1])) != 0));
            if (wordStart && !text.empty()) { text += ' '; }
            text += static_cast<char>(text.empty() ? std::toupper(c) : c);
        }
        return text;
    }

    std::string ComponentTypeInfo::setField(Component& component, std::string_view name, const PropertyValue& value) const
    {
        for (std::size_t i = 0; i < fields.size(); ++i)
        {
            const PropertyDescriptor& property = descriptor.properties[i];
            if (property.name != name && std::ranges::find(property.formerNames, name) == property.formerNames.end()) { continue; }
            if (fields[i].write(component, value)) { return {}; }
            return id() + "." + property.name + " expects " + Studio::toString(property.type) + ", not "
                 + Studio::toString(value.getType()) + " '" + value.toDisplayString() + "'";
        }
        return id() + " has no field '" + std::string{name} + "'";
    }

    void ComponentTypeInfo::connectReferences(Component& component, World& world) const
    {
        for (const FieldBinding& field : fields)
        {
            if (field.connect) { field.connect(component, world); }
        }
    }

    ComponentTypes::ComponentTypes() { registerLibraryComponents(*this); }

    ComponentTypes ComponentTypes::withRegistered()
    {
        ComponentTypes types;
        for (const Registration registration : registrations()) { registration(types); }
        return types;
    }

    bool ComponentTypes::registerAtStartup(Registration registration)
    {
        registrations().push_back(registration);
        return true;
    }

    void ComponentTypes::add(ComponentTypeInfo info)
    {
        const std::string id = info.id();
        if (id.empty()) { problems_.push_back("a component type has an empty id"); return; }
        std::vector<std::string> names;
        for (const PropertyDescriptor& property : info.descriptor.properties)
        {
            names.push_back(property.name);
            names.insert(names.end(), property.formerNames.begin(), property.formerNames.end());
        }
        std::ranges::sort(names);
        if (const auto twice = std::ranges::adjacent_find(names); twice != names.end())
        {
            problems_.push_back("component type '" + id + "' declares the field '" + *twice + "' twice");
        }
        if (types_.contains(id))
        {
            problems_.push_back("two component types are registered as '" + id + "'; the first one is used");
            return;
        }
        types_.emplace(id, std::make_shared<ComponentTypeInfo>(std::move(info)));
    }

    void ComponentTypes::markAllBuiltIn()
    {
        for (const auto& [id, info] : types_) { info->builtIn = true; }
    }

    const ComponentTypeInfo* ComponentTypes::find(std::string_view typeId) const
    {
        const auto found = types_.find(typeId);
        return found != types_.end() ? found->second.get() : nullptr;
    }

    const ComponentTypeInfo* ComponentTypes::find(const std::type_info& type) const
    {
        for (const auto& [id, info] : types_)
        {
            if (info->cppType != nullptr && *info->cppType == type) { return info.get(); }
        }
        return nullptr;
    }

    std::vector<const ComponentTypeInfo*> ComponentTypes::all() const
    {
        std::vector<const ComponentTypeInfo*> list;
        for (const auto& [id, info] : types_) { list.push_back(info.get()); }
        return list;
    }
}
