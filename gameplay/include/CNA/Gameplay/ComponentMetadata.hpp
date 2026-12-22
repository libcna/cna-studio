// SPDX-License-Identifier: MS-PL
#pragma once

/**
 * @file ComponentMetadata.hpp
 * @brief The file through which a built game tells Studio about its components.
 *
 * The game writes it after linking, from its own registrations; Studio reads it as data. So Studio
 * never loads the game's code, and it never guesses at C++ source.
 */

#include "CNA/Gameplay/ComponentType.hpp"
#include "CNA/Studio/Core/Json.hpp"

namespace CNA::Gameplay
{
    /** @brief Raised when a reader of the previous version could misunderstand the file. */
    inline constexpr int kComponentMetadataVersion = 1;

    /** @brief Describes the types in @p types that are not part of the library. */
    [[nodiscard]] Studio::JsonValue componentMetadataToJson(const ComponentTypes& types);

    struct ComponentMetadata
    {
        std::vector<Studio::ComponentDescriptor> components;
        std::string error;  ///< Why nothing was read, or empty.
    };
    [[nodiscard]] ComponentMetadata componentMetadataFromJson(const Studio::JsonValue& json);
    [[nodiscard]] ComponentMetadata loadComponentMetadata(const std::string& path);
}
