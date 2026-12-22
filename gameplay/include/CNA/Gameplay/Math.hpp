// SPDX-License-Identifier: MS-PL
#pragma once

/**
 * @file Math.hpp
 * @brief The value types gameplay code uses, and the operators that make them pleasant.
 *
 * They are the document format's own types, so a value moves between scene file, Inspector and
 * behaviour unchanged, and the gameplay rules can be tested without CNA. `CnaAccess.hpp` converts
 * them to and from `Microsoft::Xna::Framework` for code that calls CNA directly.
 */

#include "CNA/Studio/Core/StudioMath.hpp"
#include "CNA/Studio/Core/StudioMatrix.hpp"
#include "CNA/Studio/Core/Uuid.hpp"
#include "CNA/Studio/Scene/SceneTransform.hpp"

#include <cmath>

namespace CNA::Studio
{
    // Beside the types rather than in CNA::Gameplay, so that argument-dependent lookup finds them.
    [[nodiscard]] inline StudioVector3 operator+(StudioVector3 a, StudioVector3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
    [[nodiscard]] inline StudioVector3 operator-(StudioVector3 a, StudioVector3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
    [[nodiscard]] inline StudioVector3 operator-(StudioVector3 a) { return {-a.x, -a.y, -a.z}; }
    [[nodiscard]] inline StudioVector3 operator*(StudioVector3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
    [[nodiscard]] inline StudioVector3 operator*(float s, StudioVector3 a) { return a * s; }
    inline StudioVector3& operator+=(StudioVector3& a, StudioVector3 b) { return a = a + b; }
    inline StudioVector3& operator-=(StudioVector3& a, StudioVector3 b) { return a = a - b; }

    [[nodiscard]] inline StudioVector2 operator+(StudioVector2 a, StudioVector2 b) { return {a.x + b.x, a.y + b.y}; }
    [[nodiscard]] inline StudioVector2 operator-(StudioVector2 a, StudioVector2 b) { return {a.x - b.x, a.y - b.y}; }
    [[nodiscard]] inline StudioVector2 operator*(StudioVector2 a, float s) { return {a.x * s, a.y * s}; }
    inline StudioVector2& operator+=(StudioVector2& a, StudioVector2 b) { return a = a + b; }
    [[nodiscard]] inline float length(StudioVector2 v) { return std::sqrt(v.x * v.x + v.y * v.y); }
    [[nodiscard]] inline StudioVector2 normalize(StudioVector2 v)
    {
        const float magnitude = length(v);
        return magnitude > 0.0f ? v * (1.0f / magnitude) : StudioVector2{};
    }
}

namespace CNA::Gameplay
{
    using Vector2 = Studio::StudioVector2;
    using Vector3 = Studio::StudioVector3;
    using Vector4 = Studio::StudioVector4;
    using Quaternion = Studio::StudioQuaternion;
    using Color = Studio::StudioColor;
    using Rectangle = Studio::StudioRectangle;
    using Matrix = Studio::StudioMatrix;
    using Uuid = Studio::Uuid;
    using Studio::cross;
    using Studio::dot;
    using Studio::length;
    using Studio::normalize;
    using Studio::rotate;

    inline constexpr float kPi = 3.14159265358979323846f;
    [[nodiscard]] constexpr float degreesToRadians(float degrees) { return degrees * kPi / 180.0f; }

    /** @brief The rotation by @p radians around @p axis, counter-clockwise seen against the axis. */
    [[nodiscard]] inline Quaternion axisAngle(Vector3 axis, float radians)
    {
        const Vector3 unit = normalize(axis);
        const float s = std::sin(radians * 0.5f);
        return {unit.x * s, unit.y * s, unit.z * s, std::cos(radians * 0.5f)};
    }

    /** @brief Applies @p first, then @p second. */
    [[nodiscard]] inline Quaternion combine(const Quaternion& first, const Quaternion& second)
    {
        return Studio::multiply(second, first);
    }

    [[nodiscard]] inline Quaternion normalizeRotation(const Quaternion& q)
    {
        const float magnitude = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
        if (!(magnitude > 0.0f)) { return {}; }
        return {q.x / magnitude, q.y / magnitude, q.z / magnitude, q.w / magnitude};
    }
}
