// SPDX-License-Identifier: MS-PL
#pragma once

#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

/**
 * @brief A glTF file of a column that bends in its middle, with a block on its top half.
 *
 * The column is 2 high, stands on the origin and is held by "Root" at the origin and "Tip" at (0, 1, 0).
 * The node of its mesh is five times as large, which a skin has to disregard. The block hangs on "Tip"
 * without a skin, 0.4 large, at (0, 0.5, 0) from it. "Bend" turns "Tip" by 90 degrees to -X within a
 * second; "Slide" carries "Root" to x = 3 in the same time, and "Jump" there at once at its end.
 * "Grow" gives the block its shape "Tall", 0.7 higher, and the column its shape "Wide", twice as wide at its top.
 */
class AnimatedModel
{
public:
    static void write(const std::filesystem::path& path)
    {
        AnimatedModel model;
        std::vector<float> positions, weights;
        std::vector<std::uint8_t> joints;
        std::vector<std::uint16_t> indices;
        constexpr float kHalf = 0.2f;
        for (int ring = 0; ring < 3; ++ring)
        {
            for (const auto& [x, z] : {std::pair{-kHalf, kHalf}, {kHalf, kHalf}, {kHalf, -kHalf}, {-kHalf, -kHalf}})
            {
                positions.insert(positions.end(), {x, static_cast<float>(ring), z});
                joints.insert(joints.end(), {0, 1, 0, 0});
                weights.insert(weights.end(), {1.0f - static_cast<float>(ring) * 0.5f, static_cast<float>(ring) * 0.5f, 0.0f, 0.0f});
            }
        }
        const auto quad = [&indices](int a, int b, int c, int d) { for (const int i : {a, b, c, a, c, d}) { indices.push_back(static_cast<std::uint16_t>(i)); } };
        for (int ring = 0; ring < 2; ++ring) { for (int i = 0; i < 4; ++i) { quad(ring * 4 + i, ring * 4 + (i + 1) % 4, ring * 4 + 4 + (i + 1) % 4, ring * 4 + 4 + i); } }
        quad(8, 9, 10, 11);
        quad(3, 2, 1, 0);
        std::vector<float> block;
        std::vector<std::uint16_t> blockIndices;
        for (int i = 0; i < 8; ++i) { block.insert(block.end(), {(i & 1) != 0 ? kHalf : -kHalf, (i & 2) != 0 ? kHalf : -kHalf, (i & 4) != 0 ? kHalf : -kHalf}); }
        for (const auto& [a, b, c, d] : {std::array{4, 5, 7, 6}, {1, 0, 2, 3}, {5, 1, 3, 7}, {0, 4, 6, 2}, {6, 7, 3, 2}, {0, 1, 5, 4}}) { for (const int i : {a, b, c, a, c, d}) { blockIndices.push_back(static_cast<std::uint16_t>(i)); } }

        const int at = model.add(positions, 5126, "VEC3", true), index = model.add(indices, 5123, "SCALAR"), joint = model.add(joints, 5121, "VEC4"), weight = model.add(weights, 5126, "VEC4");
        const int blockAt = model.add(block, 5126, "VEC3", true), blockIndex = model.add(blockIndices, 5123, "SCALAR");
        const int bind = model.add(std::vector<float>{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, -1, 0, 1}, 5126, "MAT4");
        const int times = model.add(std::vector<float>{0.0f, 1.0f}, 5126, "SCALAR", true);
        const int turn = model.add(std::vector<float>{0, 0, 0, 1, 0, 0, 0.70710678f, 0.70710678f}, 5126, "VEC4"), way = model.add(std::vector<float>{0, 0, 0, 3, 0, 0}, 5126, "VEC3");
        std::vector<float> wide(positions.size(), 0.0f);
        for (std::size_t i = 8; i < 12; ++i) { wide[i * 3] = positions[i * 3]; }
        const int wider = model.add(wide, 5126, "VEC3", true);
        // "Tall" says only which vertices it moves: those with the second bit.
        const int moved = model.addView(std::vector<std::uint16_t>{2, 3, 6, 7}), by = model.addView(std::vector<float>{0, 0.7f, 0, 0, 0.7f, 0, 0, 0.7f, 0, 0, 0.7f, 0});
        const int taller = model.addAccessor("{\"componentType\":5126,\"count\":8,\"type\":\"VEC3\",\"min\":[0,0,0],\"max\":[0,0.7,0],\"sparse\":{\"count\":4,\"indices\":{\"bufferView\":" + std::to_string(moved)
                                             + ",\"componentType\":5123},\"values\":{\"bufferView\":" + std::to_string(by) + "}}}");
        const int amount = model.add(std::vector<float>{0.0f, 1.0f}, 5126, "SCALAR");
        const auto n = [](int i) { return std::to_string(i); };
        const auto clip = [&](const char* name, int node, const char* path, int output, const char* between) {
            return std::string{"{\"name\":\""} + name + "\",\"channels\":[{\"sampler\":0,\"target\":{\"node\":" + n(node) + ",\"path\":\"" + path + "\"}}],\"samplers\":[{\"input\":" + n(times) + ",\"output\":" + n(output)
                   + ",\"interpolation\":\"" + between + "\"}]}";
        };
        std::ofstream{path, std::ios::binary}
            << R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0,1]}],"nodes":[{"name":"Column","mesh":0,"skin":0,"scale":[5,5,5]},{"name":"Root","children":[2]},{"name":"Tip","translation":[0,1,0],"children":[3]},{"name":"Block","mesh":1,"translation":[0,0.5,0]}],)"
            << "\"meshes\":[{\"name\":\"Column\",\"primitives\":[{\"attributes\":{\"POSITION\":" << at << ",\"JOINTS_0\":" << joint << ",\"WEIGHTS_0\":" << weight << "},\"targets\":[{\"POSITION\":" << wider << "}],\"indices\":" << index << "}],\"extras\":{\"targetNames\":[\"Wide\"]}},"
            << "{\"name\":\"Block\",\"primitives\":[{\"attributes\":{\"POSITION\":" << blockAt << "},\"targets\":[{\"POSITION\":" << taller << "}],\"indices\":" << blockIndex << "}],\"extras\":{\"targetNames\":[\"Tall\"]}}],"
            << "\"skins\":[{\"joints\":[1,2],\"inverseBindMatrices\":" << bind << "}],"
            << "\"animations\":[" << clip("Bend", 2, "rotation", turn, "LINEAR") << "," << clip("Slide", 1, "translation", way, "LINEAR") << "," << clip("Jump", 1, "translation", way, "STEP")
            << ",{\"name\":\"Grow\",\"channels\":[{\"sampler\":0,\"target\":{\"node\":0,\"path\":\"weights\"}},{\"sampler\":0,\"target\":{\"node\":3,\"path\":\"weights\"}}],\"samplers\":[{\"input\":" << times << ",\"output\":" << amount << "}]}],"
            << "\"accessors\":[" << model.accessors_ << "],\"bufferViews\":[" << model.views_ << "],\"buffers\":[{\"byteLength\":" << model.bytes_.size() << ",\"uri\":\"data:application/octet-stream;base64," << base64(model.bytes_) << "\"}]}";
    }

private:
    template <typename T>
    int add(const std::vector<T>& values, int type, const std::string& shape, bool bounds = false)
    {
        const std::size_t parts = shape == "SCALAR" ? 1 : shape == "VEC3" ? 3 : shape == "VEC4" ? 4 : 16;
        const int view = addView(values);
        std::string low, high;
        for (std::size_t part = 0; bounds && part < parts; ++part)
        {
            T least = values[part], most = values[part];
            for (std::size_t i = part; i < values.size(); i += parts) { least = std::min(least, values[i]); most = std::max(most, values[i]); }
            low += (part > 0 ? "," : "") + std::to_string(least);
            high += (part > 0 ? "," : "") + std::to_string(most);
        }
        return addAccessor(std::string{"{\"bufferView\":"} + std::to_string(view) + ",\"componentType\":" + std::to_string(type) + ",\"count\":" + std::to_string(values.size() / parts) + ",\"type\":\"" + shape + "\""
                      + (bounds ? ",\"min\":[" + low + "],\"max\":[" + high + "]" : "") + "}");
    }

    int addAccessor(const std::string& accessor)
    {
        accessors_ += (count_ > 0 ? "," : "") + accessor;
        return count_++;
    }

    template <typename T>
    int addView(const std::vector<T>& values)
    {
        while (bytes_.size() % 4 != 0) { bytes_ += '\0'; }
        views_ += (viewCount_ > 0 ? "," : "") + std::string{"{\"buffer\":0,\"byteOffset\":"} + std::to_string(bytes_.size()) + ",\"byteLength\":" + std::to_string(values.size() * sizeof(T)) + "}";
        bytes_.append(reinterpret_cast<const char*>(values.data()), values.size() * sizeof(T));
        return viewCount_++;
    }

    static std::string base64(const std::string& bytes)
    {
        constexpr const char* kLetters = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        std::string text;
        for (std::size_t i = 0; i < bytes.size(); i += 3)
        {
            std::uint32_t three = 0;
            for (std::size_t k = 0; k < 3; ++k) { three = three << 8 | (i + k < bytes.size() ? static_cast<unsigned char>(bytes[i + k]) : 0u); }
            for (std::size_t k = 0; k < 4; ++k) { text += i + k <= bytes.size() ? kLetters[three >> (18 - 6 * k) & 63] : '='; }
        }
        return text;
    }

    std::string bytes_, views_, accessors_;
    int count_ = 0, viewCount_ = 0;
};
