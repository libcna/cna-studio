// SPDX-License-Identifier: MS-PL
#pragma once

/**
 * @file ModelPose.hpp
 * @brief Where the nodes of a model are at a moment of one of its animations.
 *
 * All of it is in the file's own frame: right-handed, Y up, before the import's scale factor. Only
 * `MeshPart::vertices` are mirrored and scaled.
 */

#include <string_view>
#include <vector>

#include "CNA/Studio/Core/MeshData.hpp"

namespace CNA::Studio
{
    class ModelPose
    {
    public:
        ModelPose() = default;
        /** @brief As the file was saved. */
        explicit ModelPose(const MeshData& model);

        /** @brief Moves the nodes that @p clip animates to where they are at @p seconds. The others stay. */
        void apply(const ModelClip& clip, float seconds);
        /** @brief Goes on towards @p other: 0 stays, 1 is there. */
        void blend(const ModelPose& other, float amount);
        /** @brief The same for the node @p from and all below it; the others stay. */
        void blendBelow(const MeshData& model, std::size_t from, const ModelPose& other, float amount);
        /** @brief For each node, from it to the model. */
        [[nodiscard]] std::vector<StudioMatrix> places(const MeshData& model) const;
        /** @brief How much @p node has of each of its shapes. */
        [[nodiscard]] const std::vector<float>& weights(std::size_t node) const { return locals_[node].weights; }

    private:
        struct Local { StudioVector3 translation; StudioQuaternion rotation; StudioVector3 scale{1.0f, 1.0f, 1.0f}; std::vector<float> weights; };
        void blend(std::size_t node, const ModelPose& other, float amount);
        std::vector<Local> locals_;
    };

    /** @brief The animation of that name, or the first one when @p name is empty. Null when there is none. */
    [[nodiscard]] const ModelClip* findClip(const MeshData& model, std::string_view name);

    /** @brief For each joint of @p skin, from where vertices were bound to where they are now. */
    [[nodiscard]] std::vector<StudioMatrix> skinPalette(const ModelSkin& skin, const std::vector<StudioMatrix>& places);

    /** @brief Splits @p matrix into what a node has. A skew has no place there and is lost. */
    void decompose(const StudioMatrix& matrix, ModelNode& node);

    [[nodiscard]] StudioQuaternion slerp(const StudioQuaternion& from, const StudioQuaternion& to, float amount);
}
