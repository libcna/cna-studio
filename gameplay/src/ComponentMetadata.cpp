// SPDX-License-Identifier: MS-PL
#include "CNA/Gameplay/ComponentMetadata.hpp"

#include <fstream>
#include <sstream>

namespace CNA::Gameplay
{
    using Studio::JsonValue;

    namespace
    {
        JsonValue textList(const std::vector<std::string>& texts)
        {
            JsonValue list = JsonValue::makeArray();
            for (const std::string& text : texts) { list.append(JsonValue{text}); }
            return list;
        }
        std::vector<std::string> textsFrom(const JsonValue& json)
        {
            std::vector<std::string> texts;
            for (const JsonValue& text : json.getElements()) { texts.push_back(text.asString()); }
            return texts;
        }

        JsonValue propertyToJson(const PropertyDescriptor& property)
        {
            JsonValue json = JsonValue::makeObject();
            json.set("name", JsonValue{property.name});
            json.set("displayName", JsonValue{property.displayName});
            json.set("type", JsonValue{Studio::toString(property.type)});
            json.set("default", property.defaultValue.toJson());
            if (property.elementType != PropertyType::None) { json.set("elementType", JsonValue{Studio::toString(property.elementType)}); }
            if (!property.enumOptions.empty()) { json.set("options", textList(property.enumOptions)); }
            if (!property.assetType.empty()) { json.set("assetType", JsonValue{property.assetType}); }
            if (!property.tooltip.empty()) { json.set("tooltip", JsonValue{property.tooltip}); }
            if (property.minimum != property.maximum)
            {
                json.set("minimum", JsonValue{property.minimum});
                json.set("maximum", JsonValue{property.maximum});
            }
            if (property.readOnly) { json.set("readOnly", JsonValue{true}); }
            if (!property.formerNames.empty()) { json.set("formerNames", textList(property.formerNames)); }
            return json;
        }
    }

    JsonValue componentMetadataToJson(const ComponentTypes& types)
    {
        JsonValue root = JsonValue::makeObject();
        root.set("metadataVersion", JsonValue{kComponentMetadataVersion});
        JsonValue components = JsonValue::makeArray();
        for (const ComponentTypeInfo* type : types.all())
        {
            if (type->builtIn) { continue; }
            JsonValue component = JsonValue::makeObject();
            component.set("id", JsonValue{type->id()});
            component.set("displayName", JsonValue{type->descriptor.displayName});
            component.set("category", JsonValue{type->descriptor.category});
            JsonValue properties = JsonValue::makeArray();
            for (const PropertyDescriptor& property : type->descriptor.properties) { properties.append(propertyToJson(property)); }
            component.set("properties", std::move(properties));
            components.append(std::move(component));
        }
        root.set("components", std::move(components));
        return root;
    }

    ComponentMetadata componentMetadataFromJson(const JsonValue& json)
    {
        ComponentMetadata result;
        if (!json.isObject()) { result.error = "the component metadata is not a JSON object"; return result; }
        if (const int version = json["metadataVersion"].asInt(0); version != kComponentMetadataVersion)
        {
            result.error = "the component metadata has version " + std::to_string(version) + " and this Studio reads version "
                         + std::to_string(kComponentMetadataVersion) + "; rebuild the game with the matching CnaGameplay";
            return result;
        }
        for (const JsonValue& component : json["components"].getElements())
        {
            Studio::ComponentDescriptor descriptor;
            descriptor.typeId = component["id"].asString();
            if (descriptor.typeId.empty()) { return {{}, "the component metadata has a component without an id"}; }
            descriptor.displayName = component["displayName"].asString(descriptor.typeId);
            descriptor.category = component["category"].asString("Game");
            for (const JsonValue& item : component["properties"].getElements())
            {
                PropertyDescriptor property;
                property.name = item["name"].asString();
                property.displayName = item["displayName"].asString(property.name);
                property.type = Studio::parsePropertyType(item["type"].asString());
                property.elementType = Studio::parsePropertyType(item["elementType"].asString("None"));
                if (property.name.empty() || property.type == PropertyType::None)
                {
                    return {{}, "'" + descriptor.typeId + "' has a field this Studio cannot read: '" + property.name + "'"};
                }
                property.enumOptions = textsFrom(item["options"]);
                property.assetType = item["assetType"].asString();
                property.tooltip = item["tooltip"].asString();
                property.minimum = item["minimum"].asNumber(0.0);
                property.maximum = item["maximum"].asNumber(0.0);
                property.readOnly = item["readOnly"].asBoolean(false);
                property.formerNames = textsFrom(item["formerNames"]);
                property.defaultValue = Studio::propertyValueFromJson(item["default"], property);
                descriptor.properties.push_back(std::move(property));
            }
            result.components.push_back(std::move(descriptor));
        }
        return result;
    }

    ComponentMetadata loadComponentMetadata(const std::string& path)
    {
        std::ifstream stream{path, std::ios::binary};
        if (!stream) { return {{}, "cannot read '" + path + "'"}; }
        std::ostringstream text;
        text << stream.rdbuf();
        const Studio::JsonParseResult parsed = Studio::Json::parse(text.str());
        if (!parsed.succeeded) { return {{}, "'" + path + "': " + Studio::Json::describeFailure(text.str(), parsed)}; }
        return componentMetadataFromJson(parsed.value);
    }
}
