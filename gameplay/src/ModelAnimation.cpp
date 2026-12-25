// SPDX-License-Identifier: MS-PL
#include "CNA/Gameplay/Components.hpp"
#include "CNA/Gameplay/SceneView.hpp"
#include "CNA/Gameplay/World.hpp"

#include <algorithm>

namespace CNA::Gameplay
{
    namespace
    {
        /** @brief The moment of @p clip that is @p seconds after its beginning. */
        float momentOf(const Studio::ModelClip& clip, float seconds, bool loop)
        {
            if (!(clip.duration > 0.0f)) { return 0.0f; }
            if (!loop) { return std::clamp(seconds, 0.0f, clip.duration); }
            const float rest = std::fmod(seconds, clip.duration);
            return rest < 0.0f ? rest + clip.duration : rest;
        }
    }

    void ModelAnimation::describe(ComponentType<ModelAnimation>& type)
    {
        type.label("Model Animation").category("Rendering (3D)");
        type.field("clip", &ModelAnimation::clip).label("Animation").tooltip("By its name in the model's file. The first one when this is empty.");
        type.field("movesFrom", &ModelAnimation::movesFrom).label("Animations From").asset("Model").tooltip("Another model whose animations this one plays: joints of the same names move alike.");
        type.field("speed", &ModelAnimation::speed).tooltip("2 is twice as fast, -1 backwards.");
        type.field("loop", &ModelAnimation::loop);
        type.field("playing", &ModelAnimation::playing);
        type.field("blend", &ModelAnimation::blend).label("Blend Time").tooltip("Seconds to go over from one animation to the next.");
    }

    const Studio::MeshData* ModelAnimation::model() const
    {
        const ModelRenderer* shown = entity().get<ModelRenderer>();
        return shown != nullptr ? world().model(shown->model) : nullptr;
    }

    const std::vector<Studio::ModelClip>& ModelAnimation::moves() const
    {
        static const std::vector<Studio::ModelClip> kNone;
        const Studio::MeshData* own = model();
        if (own == nullptr) { return kNone; }
        const Studio::MeshData* other = movesFrom.isSet() ? world().model(movesFrom) : nullptr;
        return other != nullptr && other != own ? world().movesFor(*own, *other) : own->clips;
    }

    const Studio::ModelClip* ModelAnimation::find(std::string_view name) const
    {
        const std::vector<Studio::ModelClip>& all = moves();
        if (name.empty()) { return all.empty() ? nullptr : &all.front(); }
        const auto found = std::ranges::find(all, name, &Studio::ModelClip::name);
        return found != all.end() ? &*found : nullptr;
    }

    const std::vector<Studio::ModelClip>& World::movesFor(const Studio::MeshData& model, const Studio::MeshData& from)
    {
        const std::pair<const void*, const void*> key{model.nodes.data(), from.nodes.data()};
        if (const auto known = moves_.find(key); known != moves_.end()) { return known->second; }
        std::vector<Studio::ModelClip>& made = moves_[key];
        std::vector<int> here(from.nodes.size(), -1);
        for (std::size_t i = 0; i < from.nodes.size(); ++i)
        {
            const auto same = std::ranges::find(model.nodes, from.nodes[i].name, &Studio::ModelNode::name);
            if (same != model.nodes.end()) { here[i] = static_cast<int>(same - model.nodes.begin()); }
        }
        for (const Studio::ModelClip& clip : from.clips)
        {
            // The topmost joint that goes from its place: the hips of a figure.
            int walker = -1;
            for (const Studio::ModelTrack& track : clip.tracks)
            {
                if (track.path == Studio::ModelTrack::Path::Translation && here[static_cast<std::size_t>(track.node)] >= 0 && (walker < 0 || track.node < walker)) { walker = track.node; }
            }
            Studio::ModelClip& mine = made.emplace_back();
            mine.name = clip.name;
            mine.duration = clip.duration;
            for (const Studio::ModelTrack& track : clip.tracks)
            {
                const int node = here[static_cast<std::size_t>(track.node)];
                if (node < 0 || track.path == Studio::ModelTrack::Path::Scale || track.path == Studio::ModelTrack::Path::Shapes) { continue; }
                if (track.path == Studio::ModelTrack::Path::Translation && track.node != walker) { continue; }
                Studio::ModelTrack& copy = mine.tracks.emplace_back(track);
                copy.node = node;
                if (track.path != Studio::ModelTrack::Path::Translation) { continue; }
                const float theirs = length(from.nodes[static_cast<std::size_t>(track.node)].translation), ours = length(model.nodes[static_cast<std::size_t>(node)].translation);
                if (theirs > 1e-6f && ours > 1e-6f) { for (float& value : copy.values) { value *= ours / theirs; } }
            }
        }
        return made;
    }

    void ModelAnimation::play(std::string name, bool looping)
    {
        if (current_) { before_ = Playing{*current_, time_, loop}; }
        faded_ = 0.0f;
        clip = std::move(name);
        current_ = clip;
        loop = looping;
        time_ = 0.0f;
        playing = true;
    }

    float ModelAnimation::duration() const
    {
        const Studio::ModelClip* found = find(clip);
        return found != nullptr ? found->duration : 0.0f;
    }

    bool ModelAnimation::isDone() const { return !loop && current_ == clip && (speed < 0.0f ? time_ <= 0.0f : time_ >= duration()); }

    std::vector<std::string> ModelAnimation::clips() const
    {
        std::vector<std::string> names;
        for (const Studio::ModelClip& one : moves()) { names.push_back(one.name); }
        return names;
    }

    void ModelAnimation::playOver(std::string on, std::string name, bool looping, float quickness)
    {
        // The one before goes while this one comes.
        for (Over& one : over_) { one.leaves = one.leaves || one.joint == on; }
        const Playing from{std::move(name), 0.0f, looping};
        over_.push_back({std::move(on), from, quickness, 0.0f, false});
    }
    void ModelAnimation::stopOver(std::string_view on)
    {
        for (Over& one : over_) { one.leaves = one.leaves || one.joint == on; }
    }
    bool ModelAnimation::isPlayingOver(std::string_view on) const
    {
        return std::ranges::any_of(over_, [&](const Over& one) { return !one.leaves && one.joint == on; });
    }

    void ModelAnimation::turnJoint(const std::string& joint, const Quaternion& by)
    {
        if (std::fabs(by.x) + std::fabs(by.y) + std::fabs(by.z) < 1.0e-5f) { turned_.erase(joint); return; }
        turned_[joint] = by;
    }

    void ModelAnimation::moveJoint(const std::string& joint, const Vector3& by)
    {
        if (std::fabs(by.x) + std::fabs(by.y) + std::fabs(by.z) < 1.0e-6f) { moved_.erase(joint); return; }
        moved_[joint] = by;
    }

    void ModelAnimation::advance(float seconds)
    {
        const Studio::MeshData* from = model();
        if (from == nullptr || from->nodes.empty()) { places_.clear(); weights_.clear(); return; }
        if (current_ != clip)
        {
            if (current_) { before_ = Playing{*current_, time_, loop}; time_ = 0.0f; }
            current_ = clip;
            faded_ = 0.0f;
        }
        const Studio::ModelClip* now = find(clip);
        if (now == nullptr && !(clip.empty() && moves().empty()) && missing_ != clip)
        {
            missing_ = clip;
            std::string names;
            for (const std::string& name : clips()) { names += (names.empty() ? "'" : ", '") + name + "'"; }
            world().log(LogLevel::Warning, "the model of '" + entity().name() + "' has no animation '" + clip + "'; it has " + (names.empty() ? "none" : names));
        }
        const float passed = playing ? seconds * speed : 0.0f;
        time_ += passed;
        if (now != nullptr) { time_ = momentOf(*now, time_, loop); }

        Studio::ModelPose pose{*from};
        if (before_)
        {
            faded_ += seconds;
            const Studio::ModelClip* old = find(before_->clip);
            if (old == nullptr || faded_ >= blend) { before_.reset(); }
            else
            {
                before_->time = momentOf(*old, before_->time + passed, before_->loop);
                pose.apply(*old, before_->time);
                Studio::ModelPose next{*from};
                if (now != nullptr) { next.apply(*now, time_); }
                const float t = faded_ / blend;
                pose.blend(next, t * t * (3.0f - 2.0f * t));
            }
        }
        if (!before_ && now != nullptr) { pose.apply(*now, time_); }
        std::erase_if(over_, [&](Over& one) {
            const auto at = std::ranges::find(from->nodes, one.joint, &Studio::ModelNode::name);
            const Studio::ModelClip* played = find(one.playing.clip);
            if (at == from->nodes.end() || played == nullptr)
            {
                world().log(LogLevel::Warning, "the model of '" + entity().name() + "' has no " + (played == nullptr ? "animation '" + one.playing.clip : "joint '" + one.joint) + "' to play over another");
                return true;
            }
            const float went = playing ? seconds * one.speed : 0.0f;
            one.playing.time = momentOf(*played, one.playing.time + went, one.playing.loop);
            // So early that it is gone when it ends.
            const float left = one.speed < 0.0f ? one.playing.time : played->duration - one.playing.time;
            if (!one.playing.loop && left <= blend * std::fabs(one.speed)) { one.leaves = true; }
            const float by = blend > 0.0f ? seconds / blend : 1.0f;
            one.share = std::clamp(one.share + (one.leaves ? -by : by), 0.0f, 1.0f);
            if (one.leaves && one.share <= 0.0f) { return true; }
            Studio::ModelPose next = pose;
            next.apply(*played, one.playing.time);
            pose.blendBelow(*from, static_cast<std::size_t>(at - from->nodes.begin()), next, one.share * one.share * (3.0f - 2.0f * one.share));
            return false;
        });
        places_ = pose.places(*from);
        const auto unknown = [&](const auto& one, const char* what) {
            if (std::ranges::contains(from->nodes, one.first, &Studio::ModelNode::name)) { return false; }
            world().log(LogLevel::Warning, "the model of '" + entity().name() + "' has no joint '" + one.first + "' to " + what);
            return true;
        };
        std::erase_if(turned_, [&](const auto& one) { return unknown(one, "turn"); });
        std::erase_if(moved_, [&](const auto& one) { return unknown(one, "move"); });
        if (!turned_.empty() || !moved_.empty())
        {
            // A joint comes before what is below it, so when one is reached all above it have been turned already.
            for (std::size_t i = 0; i < places_.size(); ++i)
            {
                const auto asked = turned_.find(from->nodes[i].name);
                const auto shifted = moved_.find(from->nodes[i].name);
                if (asked == turned_.end() && shifted == moved_.end()) { continue; }
                const Vector3 at{places_[i].m41, places_[i].m42, places_[i].m43};
                const Vector3 to = shifted == moved_.end() ? at : at + shifted->second;
                const Quaternion by = asked == turned_.end() ? Quaternion{} : asked->second;
                const Matrix turn = Studio::multiply(Studio::multiply(Studio::createTranslation(at * -1.0f), Studio::createFromQuaternion(by)), Studio::createTranslation(to));
                std::vector<bool> below(places_.size(), false);
                for (std::size_t k = i; k < places_.size(); ++k)
                {
                    const int parent = from->nodes[k].parent;
                    below[k] = k == i || (parent >= 0 && below[static_cast<std::size_t>(parent)]);
                    if (below[k]) { places_[k] = Studio::multiply(places_[k], turn); }
                }
            }
        }
        weights_.resize(from->nodes.size());
        for (std::size_t i = 0; i < weights_.size(); ++i) { weights_[i] = pose.weights(i); }
        std::erase_if(set_, [&](const auto& one) {
            bool known = false;
            for (std::size_t i = 0; i < weights_.size(); ++i)
            {
                const std::vector<std::string>& names = from->nodes[i].shapes;
                for (std::size_t k = 0; k < names.size(); ++k) { if (names[k] == one.first) { weights_[i][k] = one.second; known = true; } }
            }
            if (!known) { world().log(LogLevel::Warning, "the model of '" + entity().name() + "' has no shape '" + one.first + "'"); }
            return !known;
        });
    }

    std::vector<std::string> ModelAnimation::shapes() const
    {
        std::vector<std::string> names;
        if (const Studio::MeshData* from = model())
        {
            for (const Studio::ModelNode& one : from->nodes) { for (const std::string& name : one.shapes) { if (!std::ranges::contains(names, name)) { names.push_back(name); } } }
        }
        return names;
    }

    float ModelAnimation::shape(std::string_view name) const
    {
        const Studio::MeshData* from = model();
        if (from == nullptr || weights_.size() != from->nodes.size()) { return 0.0f; }
        for (std::size_t i = 0; i < weights_.size(); ++i)
        {
            const auto at = std::ranges::find(from->nodes[i].shapes, name);
            if (at != from->nodes[i].shapes.end()) { return weights_[i][static_cast<std::size_t>(at - from->nodes[i].shapes.begin())]; }
        }
        return 0.0f;
    }

    std::optional<Studio::ModelNode> ModelAnimation::node(std::string_view name) const
    {
        const Studio::MeshData* from = model();
        if (from == nullptr || places_.size() != from->nodes.size()) { return std::nullopt; }
        const auto found = std::ranges::find(from->nodes, name, &Studio::ModelNode::name);
        if (found == from->nodes.end()) { return std::nullopt; }
        Studio::ModelNode result;
        Studio::decompose(places_[static_cast<std::size_t>(found - from->nodes.begin())], result);
        result.translation = toRender(world(), result.translation * from->scale);
        result.rotation = toRender(world(), result.rotation);
        return result;
    }

    std::optional<Studio::WorldTransform> ModelAnimation::joint(std::string_view name) const
    {
        const std::optional<Studio::ModelNode> found = node(name);
        if (!found) { return std::nullopt; }
        const Studio::WorldTransform own = transform().world();
        const Vector3 scaled{found->translation.x * own.scale.x, found->translation.y * own.scale.y, found->translation.z * own.scale.z};
        return Studio::WorldTransform{own.position + rotate(own.rotation, scaled), combine(found->rotation, own.rotation), own.scale};
    }

    void FollowJoint::describe(ComponentType<FollowJoint>& type)
    {
        type.label("Follow Joint").category("Rendering (3D)");
        type.field("joint", &FollowJoint::joint).tooltip("The joint of the parent's animated model that this entity is held by.");
    }

    void FollowJoint::follow()
    {
        const Entity* parent = entity().parent();
        const ModelAnimation* animation = parent != nullptr ? parent->get<ModelAnimation>() : nullptr;
        if (const std::optional<Studio::ModelNode> at = animation != nullptr ? animation->node(joint) : std::nullopt)
        {
            transform().position = at->translation;
            transform().rotation = at->rotation;
        }
    }
}
