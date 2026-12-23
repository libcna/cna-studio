// SPDX-License-Identifier: MS-PL
#include "CNA/Studio/Core/ModelPose.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <span>

namespace CNA::Studio
{
    namespace
    {
        StudioQuaternion unit(const StudioQuaternion& q)
        {
            const float length = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
            return length > 0.0f ? StudioQuaternion{q.x / length, q.y / length, q.z / length, q.w / length} : StudioQuaternion{};
        }

        StudioVector3 mix(const StudioVector3& from, const StudioVector3& to, float t)
        {
            return {from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t, from.z + (to.z - from.z) * t};
        }

        /** @brief The value of @p track at @p seconds into @p result, which has as many numbers as its path. */
        void valueOf(const ModelTrack& track, float seconds, std::span<float> result)
        {
            const std::size_t width = result.size();
            const bool cubic = track.between == ModelTrack::Between::Cubic;
            // Cubic keys are three values: the way in, the value, the way out.
            const auto key = [&](std::size_t index, std::size_t part) { return std::span{track.values}.subspan((cubic ? index * 3 + part : index) * width, width); };
            const auto take = [&](std::size_t index) { std::ranges::copy(key(index, 1), result.begin()); };

            const auto after = std::upper_bound(track.times.begin(), track.times.end(), seconds);
            if (after == track.times.begin()) { return take(0); }
            if (after == track.times.end()) { return take(track.times.size() - 1); }
            const auto next = static_cast<std::size_t>(after - track.times.begin()), last = next - 1;
            if (track.between == ModelTrack::Between::Step) { return take(last); }
            const float step = track.times[next] - track.times[last];
            const float t = step > 0.0f ? (seconds - track.times[last]) / step : 0.0f;
            const auto from = key(last, 1), to = key(next, 1);
            if (cubic)
            {
                const auto out = key(last, 2), in = key(next, 0);
                const float t2 = t * t, t3 = t2 * t;
                for (std::size_t i = 0; i < width; ++i)
                {
                    result[i] = (2 * t3 - 3 * t2 + 1) * from[i] + step * (t3 - 2 * t2 + t) * out[i] + (-2 * t3 + 3 * t2) * to[i] + step * (t3 - t2) * in[i];
                }
            }
            else if (track.path == ModelTrack::Path::Rotation)
            {
                const StudioQuaternion turned = slerp({from[0], from[1], from[2], from[3]}, {to[0], to[1], to[2], to[3]}, t);
                std::ranges::copy(std::array{turned.x, turned.y, turned.z, turned.w}, result.begin());
            }
            else
            {
                for (std::size_t i = 0; i < width; ++i) { result[i] = from[i] + (to[i] - from[i]) * t; }
            }
        }
    }

    StudioQuaternion slerp(const StudioQuaternion& from, const StudioQuaternion& to, float amount)
    {
        float cosine = from.x * to.x + from.y * to.y + from.z * to.z + from.w * to.w;
        // A rotation has two quaternions; the nearer one is the shorter way.
        const float side = cosine < 0.0f ? -1.0f : 1.0f;
        cosine *= side;
        float a = 1.0f - amount, b = amount;
        if (cosine < 0.9995f)
        {
            const float angle = std::acos(cosine), sine = std::sin(angle);
            a = std::sin(a * angle) / sine;
            b = std::sin(b * angle) / sine;
        }
        b *= side;
        return unit({from.x * a + to.x * b, from.y * a + to.y * b, from.z * a + to.z * b, from.w * a + to.w * b});
    }

    void decompose(const StudioMatrix& matrix, ModelNode& node)
    {
        StudioVector3 x{matrix.m11, matrix.m12, matrix.m13}, y{matrix.m21, matrix.m22, matrix.m23}, z{matrix.m31, matrix.m32, matrix.m33};
        node.translation = {matrix.m41, matrix.m42, matrix.m43};
        node.scale = {length(x), length(y), length(z)};
        if (dot(cross(x, y), z) < 0.0f) { node.scale.x = -node.scale.x; }
        if (node.scale.x == 0.0f || node.scale.y == 0.0f || node.scale.z == 0.0f) { return; }
        x = scale(x, 1.0f / node.scale.x);
        y = scale(y, 1.0f / node.scale.y);
        z = scale(z, 1.0f / node.scale.z);
        // Through the largest of the four, so that nothing small is divided by.
        const float trace = x.x + y.y + z.z;
        StudioQuaternion& q = node.rotation;
        if (trace > 0.0f)
        {
            const float s = std::sqrt(trace + 1.0f) * 2.0f;
            q = {(y.z - z.y) / s, (z.x - x.z) / s, (x.y - y.x) / s, s / 4.0f};
        }
        else if (x.x > y.y && x.x > z.z)
        {
            const float s = std::sqrt(1.0f + x.x - y.y - z.z) * 2.0f;
            q = {s / 4.0f, (x.y + y.x) / s, (x.z + z.x) / s, (y.z - z.y) / s};
        }
        else if (y.y > z.z)
        {
            const float s = std::sqrt(1.0f + y.y - x.x - z.z) * 2.0f;
            q = {(x.y + y.x) / s, s / 4.0f, (y.z + z.y) / s, (z.x - x.z) / s};
        }
        else
        {
            const float s = std::sqrt(1.0f + z.z - x.x - y.y) * 2.0f;
            q = {(x.z + z.x) / s, (y.z + z.y) / s, s / 4.0f, (x.y - y.x) / s};
        }
    }

    ModelPose::ModelPose(const MeshData& model)
    {
        locals_.reserve(model.nodes.size());
        for (const ModelNode& node : model.nodes) { locals_.push_back({node.translation, node.rotation, node.scale, node.weights}); }
    }

    void ModelPose::apply(const ModelClip& clip, float seconds)
    {
        for (const ModelTrack& track : clip.tracks)
        {
            if (track.node < 0 || static_cast<std::size_t>(track.node) >= locals_.size()) { continue; }
            Local& local = locals_[static_cast<std::size_t>(track.node)];
            if (track.path == ModelTrack::Path::Shapes) { valueOf(track, seconds, local.weights); continue; }
            std::array<float, 4> value{};
            valueOf(track, seconds, std::span{value}.first(track.path == ModelTrack::Path::Rotation ? 4 : 3));
            switch (track.path)
            {
                case ModelTrack::Path::Translation: local.translation = {value[0], value[1], value[2]}; break;
                case ModelTrack::Path::Rotation: local.rotation = unit({value[0], value[1], value[2], value[3]}); break;
                case ModelTrack::Path::Scale: local.scale = {value[0], value[1], value[2]}; break;
                case ModelTrack::Path::Shapes: break;
            }
        }
    }

    void ModelPose::blend(const ModelPose& other, float amount)
    {
        for (std::size_t i = 0; i < std::min(locals_.size(), other.locals_.size()); ++i) { blend(i, other, amount); }
    }

    void ModelPose::blend(std::size_t node, const ModelPose& other, float amount)
    {
        Local& mine = locals_[node];
        const Local& theirs = other.locals_[node];
        mine.translation = mix(mine.translation, theirs.translation, amount);
        mine.rotation = slerp(mine.rotation, theirs.rotation, amount);
        mine.scale = mix(mine.scale, theirs.scale, amount);
        for (std::size_t i = 0; i < std::min(mine.weights.size(), theirs.weights.size()); ++i) { mine.weights[i] += (theirs.weights[i] - mine.weights[i]) * amount; }
    }

    void ModelPose::blendBelow(const MeshData& model, std::size_t from, const ModelPose& other, float amount)
    {
        const std::size_t count = std::min({locals_.size(), other.locals_.size(), model.nodes.size()});
        std::vector<bool> below(count);
        for (std::size_t i = from; i < count; ++i)
        {
            // Parents come first.
            const int parent = model.nodes[i].parent;
            below[i] = i == from || (parent >= 0 && below[static_cast<std::size_t>(parent)]);
            if (below[i]) { blend(i, other, amount); }
        }
    }

    std::vector<StudioMatrix> ModelPose::places(const MeshData& model) const
    {
        std::vector<StudioMatrix> result(locals_.size());
        for (std::size_t i = 0; i < locals_.size(); ++i)
        {
            const Local& local = locals_[i];
            result[i] = multiply(multiply(createScale(local.scale), createFromQuaternion(local.rotation)), createTranslation(local.translation));
            // Parents come first.
            if (const int parent = model.nodes[i].parent; parent >= 0) { result[i] = multiply(result[i], result[static_cast<std::size_t>(parent)]); }
        }
        return result;
    }

    const ModelClip* findClip(const MeshData& model, std::string_view name)
    {
        if (name.empty()) { return model.clips.empty() ? nullptr : &model.clips.front(); }
        const auto found = std::ranges::find(model.clips, name, &ModelClip::name);
        return found != model.clips.end() ? &*found : nullptr;
    }

    std::vector<StudioMatrix> skinPalette(const ModelSkin& skin, const std::vector<StudioMatrix>& places)
    {
        std::vector<StudioMatrix> result;
        result.reserve(skin.joints.size());
        for (std::size_t i = 0; i < skin.joints.size(); ++i) { result.push_back(multiply(skin.inverseBind[i], places[static_cast<std::size_t>(skin.joints[i])])); }
        return result;
    }
}
