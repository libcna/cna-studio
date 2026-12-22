// SPDX-License-Identifier: MS-PL
#pragma once

/** @file PrimitiveMesh.hpp @brief The geometry behind `MeshRenderer`, shared by drawing and picking. */

#include "CNA/Gameplay/Components.hpp"
#include "CNA/Studio/Core/MeshData.hpp"

namespace CNA::Gameplay
{
    /**
     * @brief The mesh of @p shape: +Y up, clockwise front faces, one part.
     *
     * `Plane` is the square from (-0.5, 0, -0.5) to (0.5, 0, 0.5), facing up.
     */
    [[nodiscard]] const Studio::MeshData& primitiveMesh(PrimitiveShape shape);
}
