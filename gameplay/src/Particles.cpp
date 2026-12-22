// SPDX-License-Identifier: MS-PL
#include "CNA/Gameplay/Components.hpp"
#include "CNA/Gameplay/World.hpp"

#include <algorithm>

namespace CNA::Gameplay
{
    void ParticleEmitter::describe(ComponentType<ParticleEmitter>& type)
    {
        type.label("Particle Emitter").category("Rendering");
        type.field("texture", &ParticleEmitter::texture).asset("Texture2D").tooltip("What each particle looks like. A soft dot without one.");
        type.field("rate", &ParticleEmitter::rate).tooltip("How many begin each second.");
        type.field("burst", &ParticleEmitter::burst).tooltip("How many begin at once, at the start.");
        type.field("duration", &ParticleEmitter::duration).tooltip("Seconds until it stops. 0 goes on for ever.");
        type.field("removeWhenDone", &ParticleEmitter::removeWhenDone).tooltip("Destroys the entity when it has stopped and the last particle is gone.");
        type.field("maximum", &ParticleEmitter::maximum).tooltip("Never more than this at a time.");
        type.field("lifetime", &ParticleEmitter::lifetime).tooltip("Seconds each of them lasts.");
        type.field("speed", &ParticleEmitter::speed).tooltip("Units per second, to where the entity's own up is.");
        type.field("angle", &ParticleEmitter::angle).range(0, 180).tooltip("Degrees they may stray from that. 180 is everywhere.");
        type.field("area", &ParticleEmitter::area).tooltip("How large the box is that they begin in.");
        type.field("variation", &ParticleEmitter::variation).range(0, 1).tooltip("How much lifetime, speed and size differ from one to the next.");
        type.field("gravityScale", &ParticleEmitter::gravityScale).tooltip("0 floats, 1 falls as a body does, -0.1 rises as smoke.");
        type.field("drag", &ParticleEmitter::drag).tooltip("How much the air slows them.");
        type.field("startSize", &ParticleEmitter::startSize);
        type.field("endSize", &ParticleEmitter::endSize);
        type.field("startColor", &ParticleEmitter::startColor);
        type.field("endColor", &ParticleEmitter::endColor);
        type.field("spin", &ParticleEmitter::spin).tooltip("Degrees per second they turn at most, either way.");
        type.field("additive", &ParticleEmitter::additive).tooltip("Adds its light to what is behind, as fire and sparks do.");
        type.field("followEntity", &ParticleEmitter::followEntity).tooltip("They move along with the entity, instead of staying behind it.");
        type.field("layerDepth", &ParticleEmitter::layerDepth).range(0, 1).tooltip("Among sprites: larger is further back.");
    }

    float ParticleEmitter::random()
    {
        // The same entity always throws the same way, so a recorded game repeats itself.
        if (seed_ == 0)
        {
            seed_ = 0x9e3779b97f4a7c15ull;
            for (const char c : entity().id().toString()) { seed_ = (seed_ ^ static_cast<unsigned char>(c)) * 0x100000001b3ull; }
            seed_ |= 1;
        }
        seed_ ^= seed_ << 13;
        seed_ ^= seed_ >> 7;
        seed_ ^= seed_ << 17;
        return static_cast<float>(seed_ >> 40) / static_cast<float>(1ull << 24);
    }

    void ParticleEmitter::add(const Vector3& from, float age)
    {
        if (particles_.size() >= static_cast<std::size_t>(std::max(maximum, 0))) { return; }
        const auto between = [&](float low, float high) { return low + (high - low) * random(); };
        const auto varied = [&](float value) { return value * between(1.0f - std::clamp(variation, 0.0f, 1.0f), 1.0f); };
        const Studio::WorldTransform at = transform().world();
        const bool yUp = world().isYUp();

        Particle particle;
        particle.life = std::max(varied(lifetime), 0.001f);
        particle.size = between(1.0f - std::clamp(variation, 0.0f, 1.0f), 1.0f);
        particle.angle = spin != 0.0f ? between(0.0f, 2.0f * kPi) : 0.0f;
        particle.turning = degreesToRadians(between(-spin, spin));

        const float spread = degreesToRadians(std::clamp(angle, 0.0f, 180.0f));
        Vector3 direction;
        if (yUp)
        {
            // Evenly over the cap of a ball, not crowded in its middle.
            const float up = between(std::cos(spread), 1.0f), side = std::sqrt(std::max(0.0f, 1.0f - up * up)), round = between(0.0f, 2.0f * kPi);
            direction = {side * std::cos(round), up, side * std::sin(round)};
        }
        else
        {
            const float turn = between(-spread, spread);
            direction = {std::sin(turn), -std::cos(turn), 0.0f};
        }
        const Vector3 offset{between(-0.5f, 0.5f) * area.x, between(-0.5f, 0.5f) * area.y, between(-0.5f, 0.5f) * (yUp ? area.z : 0.0f)};
        particle.velocity = direction * varied(speed);
        particle.position = offset;
        if (!followEntity)
        {
            const Vector3 scaled{offset.x * at.scale.x, offset.y * at.scale.y, offset.z * at.scale.z};
            particle.velocity = rotate(at.rotation, particle.velocity);
            particle.position = from + rotate(at.rotation, scaled);
        }
        particles_.push_back(particle);
        if (age > 0.0f) { move(particles_.back(), age); }
    }

    void ParticleEmitter::move(Particle& particle, float seconds) const
    {
        Vector3 pull = world().gravity() * gravityScale;
        if (followEntity)
        {
            const Quaternion q = transform().world().rotation;
            pull = rotate(Quaternion{-q.x, -q.y, -q.z, q.w}, pull);
        }
        particle.velocity += pull * seconds;
        particle.velocity = particle.velocity * std::exp(-std::max(drag, 0.0f) * seconds);
        particle.position += particle.velocity * seconds;
        particle.angle += particle.turning * seconds;
        particle.age += seconds;
    }

    void ParticleEmitter::emit(int count)
    {
        const Vector3 here = transform().worldPosition();
        for (int i = 0; i < count; ++i) { add(here, 0.0f); }
    }

    void ParticleEmitter::restart()
    {
        particles_.clear();
        running_ = 0.0f;
        owed_ = 0.0f;
        begun_ = false;
    }

    bool ParticleEmitter::isDone() const { return begun_ && duration > 0.0f && running_ >= duration && particles_.empty(); }

    void ParticleEmitter::advance(float seconds)
    {
        if (!(seconds > 0.0f)) { return; }
        for (Particle& particle : particles_) { move(particle, seconds); }
        std::erase_if(particles_, [](const Particle& particle) { return particle.age >= particle.life; });

        const Vector3 here = transform().worldPosition();
        if (!std::exchange(begun_, true))
        {
            before_ = here;
            emit(burst);
        }
        const float left = duration > 0.0f ? std::clamp(duration - running_, 0.0f, seconds) : seconds;
        owed_ += left * std::max(rate, 0.0f);
        const int due = static_cast<int>(owed_);
        owed_ -= static_cast<float>(due);
        // Spread over the time and the way since the last frame: a fast emitter leaves a line, not heaps.
        for (int i = 0; i < std::min(due, std::max(maximum, 0)); ++i)
        {
            const float ago = (static_cast<float>(i) + 0.5f) / static_cast<float>(due);
            add(here + (before_ - here) * ago, ago * left);
        }
        before_ = here;
        running_ = std::min(running_ + seconds, 1.0e6f);
    }
}
