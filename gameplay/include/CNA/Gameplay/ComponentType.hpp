// SPDX-License-Identifier: MS-PL
#pragma once

/**
 * @file ComponentType.hpp
 * @brief One declaration that gives a component its Inspector fields and its runtime binding.
 *
 *     class PlayerController : public CNA::Gameplay::Behaviour
 *     {
 *     public:
 *         static void describe(CNA::Gameplay::ComponentType<PlayerController>& type)
 *         {
 *             type.field("speed", &PlayerController::speed_).range(0, 50).tooltip("Units per second.");
 *         }
 *     private:
 *         float speed_ = 5.0f;
 *         void onUpdate(float elapsed) override;
 *     };
 *     CNA_GAMEPLAY_COMPONENT(PlayerController, "Game.PlayerController")
 *
 * The type id and the field names are what scenes store. Renaming the C++ class or member changes
 * neither; renaming a stored name needs `formerly("oldName")` so that existing scenes keep their
 * values. Defaults are read from a default-constructed object, so they are written once, in C++.
 */

#include "CNA/Gameplay/Component.hpp"
#include "CNA/Studio/Core/ComponentDescriptor.hpp"
#include "CNA/Studio/Core/PropertyValue.hpp"

#include <functional>
#include <map>
#include <optional>
#include <type_traits>
#include <typeinfo>
#include <utility>

namespace CNA::Studio { class StudioComponent; }

namespace CNA::Gameplay
{
    using Studio::PropertyDescriptor;
    using Studio::PropertyType;
    using Studio::PropertyValue;

    /** @brief How a C++ type is stored. Specialise it to expose a type of your own. */
    template <typename T>
    struct PropertyCodec
    {
        static_assert(sizeof(T) == 0, "this type cannot be exposed; specialise CNA::Gameplay::PropertyCodec, "
                                      "or use enumField() for an enum");
    };

    template <typename T, PropertyType Type>
    struct DirectCodec
    {
        static constexpr PropertyType kType = Type;
        static PropertyValue encode(const T& value) { return PropertyValue{value}; }
        static bool decode(const PropertyValue& value, T& out)
        {
            if (value.getType() != Type) { return false; }
            out = value.get<T>(out);
            return true;
        }
    };
    template <> struct PropertyCodec<bool> : DirectCodec<bool, PropertyType::Boolean> {};
    template <> struct PropertyCodec<std::string> : DirectCodec<std::string, PropertyType::String> {};
    template <> struct PropertyCodec<Color> : DirectCodec<Color, PropertyType::Color> {};
    template <> struct PropertyCodec<Vector2> : DirectCodec<Vector2, PropertyType::Vector2> {};
    template <> struct PropertyCodec<Vector3> : DirectCodec<Vector3, PropertyType::Vector3> {};
    template <> struct PropertyCodec<Vector4> : DirectCodec<Vector4, PropertyType::Vector4> {};
    template <> struct PropertyCodec<Quaternion> : DirectCodec<Quaternion, PropertyType::Quaternion> {};
    template <> struct PropertyCodec<Rectangle> : DirectCodec<Rectangle, PropertyType::Rectangle> {};

    template <typename T>
        requires(std::is_integral_v<T> && !std::is_same_v<T, bool>)
    struct PropertyCodec<T>
    {
        static constexpr PropertyType kType = PropertyType::Integer;
        static PropertyValue encode(T value) { return PropertyValue{static_cast<std::int64_t>(value)}; }
        static bool decode(const PropertyValue& value, T& out)
        {
            if (value.getType() != kType || !std::in_range<T>(value.get<std::int64_t>())) { return false; }
            out = static_cast<T>(value.get<std::int64_t>());
            return true;
        }
    };

    template <typename T>
        requires std::is_floating_point_v<T>
    struct PropertyCodec<T>
    {
        static constexpr PropertyType kType = PropertyType::Float;
        static PropertyValue encode(T value) { return PropertyValue{static_cast<float>(value)}; }
        static bool decode(const PropertyValue& value, T& out)
        {
            if (value.getType() == PropertyType::Integer) { out = static_cast<T>(value.get<std::int64_t>()); return true; }
            if (value.getType() != kType) { return false; }
            out = static_cast<T>(value.get<float>());
            return true;
        }
    };

    template <>
    struct PropertyCodec<AssetRef>
    {
        static constexpr PropertyType kType = PropertyType::AssetReference;
        static PropertyValue encode(const AssetRef& value) { return PropertyValue::AssetReference{value.id}; }
        static bool decode(const PropertyValue& value, AssetRef& out)
        {
            if (value.getType() != kType) { return false; }
            out.id = value.get<PropertyValue::AssetReference>().id;
            return true;
        }
    };

    template <>
    struct PropertyCodec<EntityRef>
    {
        static constexpr PropertyType kType = PropertyType::EntityReference;
        static PropertyValue encode(const EntityRef& value) { return PropertyValue::EntityReference{value.id()}; }
        static bool decode(const PropertyValue& value, EntityRef& out)
        {
            if (value.getType() != kType) { return false; }
            out = EntityRef{value.get<PropertyValue::EntityReference>().id};
            return true;
        }
    };

    template <typename T>
    struct PropertyCodec<std::vector<T>>
    {
        static constexpr PropertyType kType = PropertyType::List;
        static PropertyValue encode(const std::vector<T>& value)
        {
            PropertyValue::ListValue list;
            for (const T& item : value) { list.items.push_back(PropertyCodec<T>::encode(item)); }
            return PropertyValue{std::move(list)};
        }
        static bool decode(const PropertyValue& value, std::vector<T>& out)
        {
            if (value.getType() != kType) { return false; }
            std::vector<T> read;
            for (const PropertyValue& item : value.get<PropertyValue::ListValue>().items)
            {
                T element{};
                if (!PropertyCodec<T>::decode(item, element)) { return false; }
                read.push_back(std::move(element));
            }
            out = std::move(read);
            return true;
        }
    };

    /** @brief One field: what the Inspector shows, and how the live object is read and written. */
    struct FieldBinding
    {
        std::function<PropertyValue(const Component&)> read;
        /** @brief Returns false when the value has the wrong type; the field keeps what it had. */
        std::function<bool(Component&, const PropertyValue&)> write;
        /** @brief Connects entity references to the world. Null when the field holds none. */
        std::function<void(Component&, World&)> connect;
    };

    /** @brief A registered component type. */
    class ComponentTypeInfo
    {
    public:
        Studio::ComponentDescriptor descriptor;
        std::vector<FieldBinding> fields;  ///< Parallel to `descriptor.properties`.
        std::function<std::unique_ptr<Component>()> create;
        int executionOrder = 0;
        const std::type_info* cppType = nullptr;
        /** @brief Part of the library, so Studio knows it without reading the game's metadata. */
        bool builtIn = false;

        [[nodiscard]] const std::string& id() const { return descriptor.typeId; }

        /**
         * @brief Writes one field by its stored name, current or former.
         * @return Why not, or an empty string.
         */
        [[nodiscard]] std::string setField(Component& component, std::string_view name, const PropertyValue& value) const;
        void connectReferences(Component& component, World& world) const;
    };

    /** @brief Refines the field declared last. */
    class FieldOptions
    {
    public:
        explicit FieldOptions(PropertyDescriptor& descriptor) : descriptor_(&descriptor) {}
        FieldOptions& label(std::string text) { descriptor_->displayName = std::move(text); return *this; }
        FieldOptions& tooltip(std::string text) { descriptor_->tooltip = std::move(text); return *this; }
        FieldOptions& range(double minimum, double maximum)
        {
            descriptor_->minimum = minimum;
            descriptor_->maximum = maximum;
            return *this;
        }
        /** @brief Which assets an `AssetRef` accepts: "Texture2D", "Model", "SoundEffect", ... */
        FieldOptions& asset(std::string type) { descriptor_->assetType = std::move(type); return *this; }
        FieldOptions& readOnly() { descriptor_->readOnly = true; return *this; }
        /** @brief A name this field was stored under before. */
        FieldOptions& formerly(std::string name) { descriptor_->formerNames.push_back(std::move(name)); return *this; }

    private:
        PropertyDescriptor* descriptor_;
    };

    /** @brief Handed to `T::describe`. */
    template <typename T>
    class ComponentType
    {
    public:
        explicit ComponentType(ComponentTypeInfo& info) : info_(info) {}

        ComponentType& label(std::string text) { info_.descriptor.displayName = std::move(text); return *this; }
        ComponentType& category(std::string text) { info_.descriptor.category = std::move(text); return *this; }
        /** @brief Lower runs earlier in every phase. The default is 0. */
        ComponentType& executionOrder(int order) { info_.executionOrder = order; return *this; }

        template <typename M, typename Owner>
        FieldOptions field(std::string name, M Owner::* member)
        {
            using Codec = PropertyCodec<M>;
            PropertyDescriptor property = make(std::move(name), Codec::kType, Codec::encode(defaults_.*member));
            if constexpr (requires { typename M::value_type; } && Codec::kType == PropertyType::List)
            {
                property.elementType = PropertyCodec<typename M::value_type>::kType;
            }
            FieldBinding binding;
            binding.read = [member](const Component& c) { return Codec::encode(static_cast<const T&>(c).*member); };
            binding.write = [member](Component& c, const PropertyValue& v) { return Codec::decode(v, static_cast<T&>(c).*member); };
            if constexpr (std::is_same_v<M, EntityRef>)
            {
                binding.connect = [member](Component& c, World& w) { (static_cast<T&>(c).*member).bind(&w); };
            }
            else if constexpr (std::is_same_v<M, std::vector<EntityRef>>)
            {
                binding.connect = [member](Component& c, World& w) {
                    for (EntityRef& reference : static_cast<T&>(c).*member) { reference.bind(&w); }
                };
            }
            return append(std::move(property), std::move(binding));
        }

        /** @brief An enum, stored by the given names so that reordering the C++ enum changes no scene. */
        template <typename E, typename Owner>
        FieldOptions enumField(std::string name, E Owner::* member, std::vector<std::pair<std::string, E>> options)
        {
            const auto nameOf = [options](E value) {
                for (const auto& [text, option] : options) { if (option == value) { return text; } }
                return options.empty() ? std::string{} : options.front().first;
            };
            PropertyDescriptor property = make(std::move(name), PropertyType::Enum,
                                               PropertyValue::EnumValue{nameOf(defaults_.*member)});
            for (const auto& [text, option] : options) { property.enumOptions.push_back(text); }
            FieldBinding binding;
            binding.read = [member, nameOf](const Component& c) {
                return PropertyValue{PropertyValue::EnumValue{nameOf(static_cast<const T&>(c).*member)}};
            };
            binding.write = [member, options](Component& c, const PropertyValue& v) {
                if (v.getType() != PropertyType::Enum) { return false; }
                const std::string wanted = v.get<PropertyValue::EnumValue>().name;
                for (const auto& [text, option] : options)
                {
                    if (text == wanted) { static_cast<T&>(c).*member = option; return true; }
                }
                return false;
            };
            return append(std::move(property), std::move(binding));
        }

    private:
        static PropertyDescriptor make(std::string name, PropertyType type, PropertyValue defaultValue);
        FieldOptions append(PropertyDescriptor property, FieldBinding binding)
        {
            info_.descriptor.properties.push_back(std::move(property));
            info_.fields.push_back(std::move(binding));
            return FieldOptions{info_.descriptor.properties.back()};
        }

        ComponentTypeInfo& info_;
        T defaults_{};
    };

    /** @brief "moveSpeed" becomes "Move Speed". */
    [[nodiscard]] std::string displayNameFor(std::string_view identifier);

    template <typename T>
    PropertyDescriptor ComponentType<T>::make(std::string name, PropertyType type, PropertyValue defaultValue)
    {
        PropertyDescriptor property;
        property.displayName = displayNameFor(name);
        property.name = std::move(name);
        property.type = type;
        property.defaultValue = std::move(defaultValue);
        return property;
    }

    /** @brief The component types a world can create. */
    class ComponentTypes
    {
    public:
        /** @brief The library's own components, and nothing else. */
        ComponentTypes();

        /** @brief Those, plus every `CNA_GAMEPLAY_COMPONENT` linked into this program. */
        [[nodiscard]] static ComponentTypes withRegistered();

        template <typename T>
        void add(std::string typeId)
        {
            static_assert(std::is_base_of_v<Component, T>);
            ComponentTypeInfo info;
            info.descriptor.typeId = std::move(typeId);
            info.descriptor.category = "Game";
            const std::size_t dot = info.descriptor.typeId.rfind('.');
            info.descriptor.displayName = displayNameFor(
                std::string_view{info.descriptor.typeId}.substr(dot == std::string::npos ? 0 : dot + 1));
            info.create = [] { return std::make_unique<T>(); };
            info.cppType = &typeid(T);
            if constexpr (requires(ComponentType<T>& type) { T::describe(type); })
            {
                ComponentType<T> type{info};
                T::describe(type);
            }
            add(std::move(info));
        }
        void add(ComponentTypeInfo info);
        /** @brief Marks what is registered so far as part of the library. */
        void markAllBuiltIn();

        [[nodiscard]] const ComponentTypeInfo* find(std::string_view typeId) const;
        [[nodiscard]] const ComponentTypeInfo* find(const std::type_info& type) const;
        [[nodiscard]] std::vector<const ComponentTypeInfo*> all() const;
        /** @brief Mistakes in declarations: two types with one id, two fields with one name. */
        [[nodiscard]] const std::vector<std::string>& problems() const { return problems_; }

        using Registration = void (*)(ComponentTypes&);
        static bool registerAtStartup(Registration registration);

    private:
        // Behind pointers: worlds and components keep the address of a type.
        std::map<std::string, std::shared_ptr<ComponentTypeInfo>, std::less<>> types_;
        std::vector<std::string> problems_;
    };
}

/**
 * @brief Makes @p Type available to scenes as @p Id. Put it in the .cpp of the behaviour.
 *
 * The file must be compiled into the game itself: a linker drops unreferenced files of a static
 * library, and the registration with them.
 */
#define CNA_GAMEPLAY_COMPONENT(Type, Id)                                                                \
    namespace                                                                                           \
    {                                                                                                   \
        [[maybe_unused]] const bool cnaGameplayRegistered##Type = ::CNA::Gameplay::ComponentTypes::registerAtStartup( \
            [](::CNA::Gameplay::ComponentTypes& types) { types.add<Type>(Id); });                       \
    }
