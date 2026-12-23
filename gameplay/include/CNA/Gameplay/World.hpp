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
#include "CNA/Studio/Core/MeshData.hpp"
#include "CNA/Studio/Scene/SceneDocument.hpp"

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <typeindex>
#include <unordered_map>

namespace CNA::Gameplay
{
    class ModelShapes;
    class Physics;
    struct QueryFilter;
    struct RayHit;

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
        /** @brief What pulls each `RigidBody`, in units per second squared. */
        [[nodiscard]] Vector3 gravity() const;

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

        /** @brief Lets components see the models they are about; without it there are none. */
        void setModelProvider(Studio::MeshProvider provider) { models_ = std::move(provider); }
        [[nodiscard]] const Studio::MeshData* model(const AssetRef& asset) const { return models_ && asset.isSet() ? models_(asset.id) : nullptr; }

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

        // -- layers -----------------------------------------------------------------------------
        /** @brief What an entity without a `Layer` is on. The project's first. */
        void setDefaultLayer(std::string layer) { defaultLayer_ = std::move(layer); }
        /** @brief The layer of the entity's `Layer`, or the default. */
        [[nodiscard]] const std::string& layerOf(const Entity& entity) const;
        /**
         * @brief Whether what is on one layer touches what is on the other; both may be the same.
         *
         * A collider is on the layer of its own entity, or else of the one whose body it is part of.
         * The project says how this begins.
         */
        void setLayersCollide(const std::string& one, const std::string& other, bool collide);
        [[nodiscard]] bool layersCollide(const std::string& one, const std::string& other) const;

        /** @brief What `CnaAccess.hpp` finds the graphics device through. Null without a host. */
        [[nodiscard]] void* host() const { return host_; }
        void setHost(void* host) { host_ = host; }

        /** @brief Two that touch, as the runtime keeps them; behaviours are told by `Collision`. The normal points at the first. */
        struct Touch { Vector3 point; Vector3 normal; bool trigger = false; };
        using Pair = std::pair<Uuid, Uuid>;
        using Touches = std::map<Pair, Touch>;

        // -- where the time goes ----------------------------------------------------------------
        struct Cost { double seconds = 0.0; std::uint64_t calls = 0; };
        /** @brief Seconds of this thread. A behaviour's do not hold those of others it caused to run. */
        struct Profile
        {
            std::map<std::string, Cost> behaviours;  ///< By type.
            double physics = 0.0;
            double effects = 0.0;  ///< Animations and particles.
        };
        /** @brief Measures from now on, or no longer. Studio's Profiler asks for it. */
        void setProfiling(bool profiling) { profiling_ = profiling; }
        /** @brief What was measured since the last call. */
        [[nodiscard]] Profile takeProfile();

        /** @brief The shapes of models, as physics uses them. */
        [[nodiscard]] ModelShapes& modelShapes();

    private:
        friend class Entity;
        friend class Component;
        friend class Physics;
        friend std::optional<RayHit> raycast(World&, const Vector3&, const Vector3&, float, const QueryFilter&);
        friend std::vector<Entity*> overlapSphere(World&, const Vector3&, float, const QueryFilter&);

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
        void simulate();
        [[nodiscard]] Physics& physics();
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
        Touches touching_;
        std::unique_ptr<ModelShapes> modelShapes_;
        std::unique_ptr<Physics> physics_;
        std::string defaultLayer_ = "Default";
        std::set<std::pair<std::string, std::string>> separateLayers_;  ///< The lesser name first.
        int separations_ = 0;  ///< Counts the changes of it.
        PrefabFactory prefabFactory_;
        Studio::MeshProvider models_;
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
        bool profiling_ = false;
        double profiledWithin_ = 0.0;  ///< Of the calls inside the one that runs.
        std::unordered_map<std::type_index, std::pair<const ComponentTypeInfo*, Cost>> costs_;
        double physicsTime_ = 0.0;
        double effectsTime_ = 0.0;
    };
}
