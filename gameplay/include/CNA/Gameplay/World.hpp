// SPDX-License-Identifier: MS-PL
#pragma once

/**
 * @file World.hpp
 * @brief The live scene: owns the entities, runs the behaviours, keeps the time.
 *
 * `Component.hpp` specifies the order of callbacks. A world with `WorldMode::Preview` holds the same
 * entities and components and never calls a behaviour; the editor draws its viewport from one, which
 * is how the viewport, Play and the shipped game come to share one interpretation of a scene.
 */

#include "CNA/Gameplay/ComponentType.hpp"
#include "CNA/Gameplay/Input.hpp"
#include "CNA/Studio/Scene/SceneDocument.hpp"

#include <functional>
#include <set>
#include <unordered_map>

namespace CNA::Gameplay
{
    enum class WorldMode { Simulation, Preview };
    enum class LogLevel { Info, Warning, Error };

    class World
    {
    public:
        static constexpr float kDefaultFixedStep = 1.0f / 60.0f;
        /** @brief Fixed steps one frame may catch up; time beyond that is dropped, not owed. */
        static constexpr int kMaximumStepsPerFrame = 8;

        explicit World(std::shared_ptr<const ComponentTypes> types,
                       Studio::SceneCoordinates coordinates = Studio::SceneCoordinates::YUp,
                       WorldMode mode = WorldMode::Simulation);
        ~World();
        World(const World&) = delete;
        World& operator=(const World&) = delete;

        [[nodiscard]] const ComponentTypes& types() const { return *types_; }
        [[nodiscard]] WorldMode mode() const { return mode_; }
        [[nodiscard]] Studio::SceneCoordinates coordinates() const { return coordinates_; }
        [[nodiscard]] bool isYUp() const { return coordinates_ == Studio::SceneCoordinates::YUp; }
        [[nodiscard]] const Studio::SceneEnvironment& environment() const { return environment_; }
        void setEnvironment(const Studio::SceneEnvironment& environment) { environment_ = environment; }

        // -- entities ---------------------------------------------------------------------------
        Entity& createEntity(std::string name, Entity* parent = nullptr, const Uuid& id = {});
        /** @brief Destroys @p entity and everything below it; see `Component.hpp` for when. */
        void destroy(Entity& entity);
        [[nodiscard]] Entity* find(EntityHandle handle) const;
        [[nodiscard]] Entity* find(const Uuid& id) const;
        /** @brief The first entity of that name in creation order. Prefer an `EntityRef` field. */
        [[nodiscard]] Entity* find(std::string_view name) const;
        /** @brief Every entity not being destroyed, in creation order. */
        [[nodiscard]] std::vector<Entity*> entities() const;
        [[nodiscard]] std::size_t entityCount() const { return byId_.size(); }

        /** @brief Calls @p visit for each active component that is a `T`, in creation order. */
        template <typename T, typename Visitor>
        void each(Visitor&& visit) const
        {
            for (Entity* entity : entities())
            {
                if (!entity->isActive()) { continue; }
                for (std::size_t i = 0; i < entity->components().size(); ++i)
                {
                    T* component = dynamic_cast<T*>(entity->components()[i].get());
                    if (component != nullptr && component->isActive()) { visit(*component); }
                }
            }
        }

        /** @brief Creates a prefab's entities; null when the asset is missing or not a prefab. */
        Entity* instantiate(const AssetRef& prefab, Entity* parent = nullptr);
        using PrefabFactory = std::function<Entity*(World&, const Uuid& asset, Entity* parent)>;
        void setPrefabFactory(PrefabFactory factory) { prefabFactory_ = std::move(factory); }

        // -- running ----------------------------------------------------------------------------
        /**
         * @brief Initialises and enables everything created so far.
         *
         * Until then entities can be built up in any order, and nothing is called.
         */
        void start();
        [[nodiscard]] bool hasStarted() const { return started_; }

        /** @brief One frame: the fixed steps that are due, then update, then late update. */
        void advance(float elapsedSeconds);

        [[nodiscard]] float fixedStep() const { return fixedStep_; }
        void setFixedStep(float seconds);
        [[nodiscard]] double time() const { return time_; }             ///< Simulated seconds.
        [[nodiscard]] std::uint64_t frameCount() const { return frames_; }
        [[nodiscard]] std::uint64_t fixedStepCount() const { return fixedSteps_; }

        [[nodiscard]] Input& input() { return input_; }
        [[nodiscard]] const Input& input() const { return input_; }

        // -- the program around it --------------------------------------------------------------
        /** @brief Asks the game to end after this frame. */
        void quit() { quitRequested_ = true; }
        [[nodiscard]] bool quitRequested() const { return quitRequested_; }
        /** @brief Asks for another scene, by project-relative path, after this frame. */
        void loadScene(std::string path) { requestedScene_ = std::move(path); }
        [[nodiscard]] std::string takeRequestedScene() { return std::exchange(requestedScene_, {}); }

        using LogSink = std::function<void(LogLevel, const std::string&)>;
        void setLogSink(LogSink sink) { logSink_ = std::move(sink); }
        void log(LogLevel level, const std::string& message) const;

        /** @brief What `CnaAccess.hpp` finds the graphics device through. Null without a host. */
        [[nodiscard]] void* host() const { return host_; }
        void setHost(void* host) { host_ = host; }

    private:
        friend class Entity;
        friend class Component;

        struct Slot
        {
            std::unique_ptr<Entity> entity;
            std::uint32_t generation = 0;
        };

        void adopt(Behaviour& behaviour);
        void refreshActivity(Entity& entity);
        void refreshActivity(Behaviour& behaviour);
        void markDestroyed(Entity& entity);
        void freeDestroyed();
        void startPending();
        void sortBehaviours();
        void runPhase(const char* name, void (Behaviour::*callback)(float), float seconds);
        void detectCollisions();
        void retire(Behaviour& behaviour);
        template <typename Call>
        void guarded(Behaviour& behaviour, const char* callback, Call&& call);
        [[nodiscard]] bool inPhase() const { return phaseDepth_ > 0; }

        std::shared_ptr<const ComponentTypes> types_;
        Studio::SceneCoordinates coordinates_;
        WorldMode mode_;
        Studio::SceneEnvironment environment_;
        std::vector<Slot> slots_;
        std::vector<std::uint32_t> freeSlots_;
        std::vector<Entity*> order_;
        std::unordered_map<Uuid, Entity*> byId_;
        std::vector<Behaviour*> behaviours_;
        bool behavioursUnsorted_ = false;
        bool destructionPending_ = false;
        std::uint64_t nextSequence_ = 0;
        using Pair = std::pair<Uuid, Uuid>;
        std::set<Pair> touching_;
        PrefabFactory prefabFactory_;
        Input input_;
        bool started_ = false;
        int phaseDepth_ = 0;
        float fixedStep_ = kDefaultFixedStep;
        double accumulator_ = 0.0;
        double time_ = 0.0;
        std::uint64_t frames_ = 0;
        std::uint64_t fixedSteps_ = 0;
        bool quitRequested_ = false;
        std::string requestedScene_;
        LogSink logSink_;
        void* host_ = nullptr;
    };
}
