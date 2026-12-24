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
#include "CNA/Gameplay/Progress.hpp"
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
    class Ui;
    struct UiEvent;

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
            const std::shared_ptr<const Census> all = census<T>();
            const std::uint64_t seen = censusOf_;
            for (const Census::value_type& one : *all)
            {
                // The visit may have destroyed some of those that are still to come.
                if (seen != censusOf_ && !holds(one.entity, one.component)) { continue; }
                T* component = static_cast<T*>(one.as);
                if (one.component->isActive()) { visit(*component); }
            }
        }

        /** @brief Creates a prefab's entities; null when the asset is missing or not a prefab. */
        Entity* instantiate(const AssetRef& prefab, Entity* parent = nullptr);
        using PrefabFactory = std::function<Entity*(World&, const Uuid& asset, Entity* parent)>;
        void setPrefabFactory(PrefabFactory factory) { prefabFactory_ = std::move(factory); }

        /** @brief Reads the scenes that a `SceneInclude` names; without it they stay out. Null when there is no such one. */
        using SceneReader = std::function<std::shared_ptr<const Studio::SceneDocument>(const std::string& path)>;
        void setSceneReader(SceneReader reader) { scenes_ = std::move(reader); }
        [[nodiscard]] std::shared_ptr<const Studio::SceneDocument> readScene(const std::string& path) const { return scenes_ ? scenes_(path) : nullptr; }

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

        /**
         * @brief How fast the game's time goes: 0 stands still, 0.5 is half as fast.
         *
         * At 0 nothing falls and no animation moves; `onUpdate` and `onLateUpdate` are still called, with 0, and
         * the interface works, so that a pause menu can be left again.
         */
        void setTimeScale(float scale) { timeScale_ = scale > 0.0f ? scale : 0.0f; }
        [[nodiscard]] float timeScale() const { return timeScale_; }
        /** @brief Seconds of the player's clock that this frame lasts, whatever the time scale. */
        [[nodiscard]] float realElapsed() const { return realElapsed_; }

        /** @brief The menus on the window; see `Ui.hpp`. */
        [[nodiscard]] Ui& ui() const { return *ui_; }

        [[nodiscard]] Input& input() { return input_; }
        [[nodiscard]] const Input& input() const { return input_; }

        // -- the program around it --------------------------------------------------------------
        /** @brief Asks the game to end after this frame. */
        void quit() { quitRequested_ = true; }
        [[nodiscard]] bool quitRequested() const { return quitRequested_; }
        /**
         * @brief Asks for another scene, by project-relative path, after this frame.
         * @param fade Seconds in which the picture goes dark before it, and as many in which it comes back.
         */
        void loadScene(std::string path, float fade = 0.0f) { requestedScene_ = std::move(path); requestedFade_ = fade; }
        [[nodiscard]] std::string takeRequestedScene() { return std::exchange(requestedScene_, {}); }
        [[nodiscard]] float requestedFade() const { return requestedFade_; }
        /** @brief How dark the picture is: 0 not at all, 1 black. */
        void setCurtain(float share) { curtain_ = share; }
        [[nodiscard]] float curtain() const { return curtain_; }

        /** @brief What the player has reached. It outlives the scene; `save` makes it outlive the game. */
        [[nodiscard]] Progress& progress() const { return *progress_; }
        /** @brief What the player chose. Read when the game begins. "volume" and "volume.NAME" are heard at once. */
        [[nodiscard]] Progress& settings() const { return *settings_; }
        /**
         * @brief Lets the player choose the keys of an action, or of a side of an axis such as "MoveX+".
         *
         * It is remembered in `settings()` as "input.<name>"; save them to keep it. No keys: back to the project's own,
         * from the next scene on. @return False for a name that is not bound.
         */
        bool rebind(std::string_view name, const std::vector<std::string>& keys);
        /** @brief Applies what `rebind` remembered. */
        void applyBindings();
        void keepValuesIn(std::shared_ptr<Progress> progress, std::shared_ptr<Progress> settings) { progress_ = std::move(progress); settings_ = std::move(settings); }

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
            /** @brief Getting pictures ready and sending them to be drawn: the processor's part. What a frame took beyond
                all of these, it waited for the graphics card or for the screen. */
            double drawing = 0.0;
            int draws = 0;      ///< Draw calls of the last picture.
            int triangles = 0;  ///< And its triangles.
        };
        /** @brief What draws the pictures: the renderer and, where the driver says it, the driver's name, as
            "OPENGLES3: AMD Radeon Graphics". Empty before the first picture and in a world nobody draws. A game shows it
            to a player who asks why it is slow: a driver that draws on the processor is the usual answer. */
        [[nodiscard]] const std::string& drawnBy() const { return drawnBy_; }
        void setDrawnBy(std::string name) { drawnBy_ = std::move(name); }
        /** @brief The host says what a picture cost; kept only while measuring. */
        void noteDrawing(double seconds, int draws, int triangles)
        {
            if (profiling_) { drawingTime_ += seconds; draws_ = draws; triangles_ = triangles; }
        }
        /** @brief Measures from now on, or no longer. Studio's Profiler asks for it. */
        void setProfiling(bool profiling) { profiling_ = profiling; }
        /** @brief What was measured since the last call. */
        [[nodiscard]] Profile takeProfile();

        /** @brief The animations of @p from, as they move the joints of the same names in @p model. Made once for each pair. */
        [[nodiscard]] const std::vector<Studio::ModelClip>& movesFor(const Studio::MeshData& model, const Studio::MeshData& from);

        /** @brief The shapes of models, as physics uses them. */
        [[nodiscard]] ModelShapes& modelShapes();

    private:
        friend class Entity;
        friend class Component;
        friend class Physics;
        friend class Ui;
        friend std::optional<RayHit> raycast(World&, const Vector3&, const Vector3&, float, const QueryFilter&);
        friend std::vector<Entity*> overlapSphere(World&, const Vector3&, float, const QueryFilter&);

        struct Slot
        {
            std::unique_ptr<Entity> entity;
            std::uint32_t generation = 0;
        };

        /** @brief All components of one type, so that a frame does not look for them among thousands of entities. */
        struct Counted { EntityHandle entity; const Component* component; void* as; };
        using Census = std::vector<Counted>;
        template <typename T>
        [[nodiscard]] std::shared_ptr<const Census> census() const
        {
            if (countedAt_ != censusOf_) { counted_.clear(); countedAt_ = censusOf_; }
            std::shared_ptr<const Census>& kept = counted_[typeid(T)];
            if (kept == nullptr)
            {
                auto made = std::make_shared<Census>();
                for (const Entity* entity : order_)
                {
                    if (entity->isDestroyed()) { continue; }
                    for (const std::unique_ptr<Component>& component : entity->components())
                    {
                        if (T* found = dynamic_cast<T*>(component.get())) { made->push_back({entity->handle(), component.get(), found}); }
                    }
                }
                kept = std::move(made);
            }
            return kept;
        }
        [[nodiscard]] bool holds(EntityHandle entity, const Component* component) const;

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
        void tell(const UiEvent& event);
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
        /** @brief The first entity of each name, in creation order, so that `find` by name does not walk through a world
            of thousands for every word a game writes on its screen. Made when asked for; kept as entities come, made
            again when one that was the first of its name goes or any is named anew. */
        struct NameHash
        {
            using is_transparent = void;
            std::size_t operator()(std::string_view text) const { return std::hash<std::string_view>{}(text); }
        };
        mutable std::unordered_map<std::string, Entity*, NameHash, std::equal_to<>> byName_;
        mutable bool namesKnown_ = false;
        std::vector<Behaviour*> behaviours_;
        bool behavioursUnsorted_ = false;
        bool destructionPending_ = false;
        std::uint64_t nextSequence_ = 0;
        std::uint64_t censusOf_ = 1;  ///< Another number whenever a component came or went.
        mutable std::uint64_t countedAt_ = 0;
        mutable std::unordered_map<std::type_index, std::shared_ptr<const Census>> counted_;
        Touches touching_;
        std::unique_ptr<ModelShapes> modelShapes_;
        std::unique_ptr<Physics> physics_;
        std::string defaultLayer_ = "Default";
        std::set<std::pair<std::string, std::string>> separateLayers_;  ///< The lesser name first.
        int separations_ = 0;  ///< Counts the changes of it.
        PrefabFactory prefabFactory_;
        std::map<std::pair<const void*, const void*>, std::vector<Studio::ModelClip>> moves_;  ///< By the nodes of both models.
        SceneReader scenes_;
        Studio::MeshProvider models_;
        Input input_;
        std::unique_ptr<Ui> ui_;
        std::shared_ptr<Progress> progress_ = std::make_shared<Progress>();
        std::shared_ptr<Progress> settings_ = std::make_shared<Progress>();
        float timeScale_ = 1.0f;
        float realElapsed_ = 0.0f;
        float curtain_ = 0.0f;
        float requestedFade_ = 0.0f;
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
        std::string drawnBy_;
        double drawingTime_ = 0.0;
        int draws_ = 0;
        int triangles_ = 0;
    };
}
