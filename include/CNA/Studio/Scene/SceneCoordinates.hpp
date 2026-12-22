#pragma once

/**
 * @file SceneCoordinates.hpp
 * @brief Turns a +Y down scene into a +Y up one that shows the same picture.
 *
 * Never done by opening or saving: the user asks for it, and can undo it. See docs/COORDINATES.md.
 *
 * SPDX-License-Identifier: MS-PL
 */

#include <memory>
#include <string>
#include <vector>

#include "CNA/Studio/Core/StudioCommand.hpp"
#include "CNA/Studio/Scene/SceneDocument.hpp"

namespace CNA::Studio
{
    /** @brief Mirrors positions and rotations, and turns cameras and lights to their new forward. */
    class ConvertSceneCoordinatesCommand final : public StudioCommand
    {
    public:
        explicit ConvertSceneCoordinatesCommand(SceneDocument& document);

        void execute() override;
        void undo() override;
        [[nodiscard]] std::string getDescription() const override { return "Convert scene to +Y up"; }

        /** @brief What the conversion cannot know, for the user to check. Filled by the constructor. */
        [[nodiscard]] const std::vector<std::string>& getWarnings() const { return warnings_; }

    private:
        struct Change
        {
            Uuid id;
            StudioEntity before;
            StudioEntity after;
        };
        void apply(StudioEntity Change::* side, SceneCoordinates coordinates);

        SceneDocument* document_;
        SceneCoordinates oldCoordinates_;
        std::vector<Change> changes_;
        std::vector<std::string> warnings_;
    };
}
