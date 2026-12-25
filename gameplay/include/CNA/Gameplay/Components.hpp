// SPDX-License-Identifier: MS-PL
#pragma once

/**
 * @file Components.hpp
 * @brief The components every game has. Their type ids and fields are those of `.cnascene`.
 *
 * They are data: the renderer and the audio player read them, and none has a callback of its own,
 * except that `World` advances animations and particles.
 */

#include "CNA/Gameplay/ComponentType.hpp"
#include "CNA/Studio/Core/ModelPose.hpp"
#include "CNA/Studio/Scene/SceneTransform.hpp"

#include <map>

namespace CNA::Gameplay
{
    enum class ProjectionKind { Orthographic, Perspective };

    class Camera final : public Component
    {
    public:
        static void describe(ComponentType<Camera>& type);
        ProjectionKind projection = ProjectionKind::Orthographic;
        float orthographicSize = 600.0f;  ///< Visible height in world units.
        float fieldOfView = 45.0f;        ///< Vertical, in degrees.
        float nearPlane = 0.1f;
        float farPlane = 1000.0f;
        Color clearColor{100, 149, 237, 255};
        bool isPrimary = true;
    };

    enum class LightKind { Directional, Point, Spot };

    class Light final : public Component
    {
    public:
        static void describe(ComponentType<Light>& type);
        LightKind kind = LightKind::Directional;
        Color color;
        float intensity = 1.0f;
        float range = 10.0f;
        float innerAngle = 25.0f;  ///< Half-angles, in degrees.
        float outerAngle = 35.0f;
        float drawDistance = 0.0f;  ///< Farther from the camera than this it gives no light, and little before that. 0: always.
    };

    /**
     * @brief Another scene of the project, as part of this one: a city in which many missions take place.
     *
     * Its entities are made below this one when the scene opens, always with the same ids. What surrounds
     * the scene, its sky and its fog, is that of the scene that includes; a camera of the included one is
     * never the primary one.
     */
    class SceneInclude final : public Component
    {
    public:
        static void describe(ComponentType<SceneInclude>& type);
        std::string scene;  ///< "Scenes/City.cnascene"
    };

    /** @brief The simple solids that need no asset. All have a size of 1 and are centred, except that `Plane` lies flat. */
    enum class PrimitiveShape { Box, Sphere, Cylinder, Plane };

    class MeshRenderer final : public Component
    {
    public:
        static void describe(ComponentType<MeshRenderer>& type);
        PrimitiveShape shape = PrimitiveShape::Box;
        Color color;
        AssetRef material;  ///< Replaces everything but `color`, which multiplies it.
        bool castShadows = true;
    };

    class ModelRenderer final : public Component
    {
    public:
        static void describe(ComponentType<ModelRenderer>& type);
        AssetRef model;
        AssetRef material;
        /** @brief Overrides for single parts, by the part's name. */
        std::vector<std::pair<std::string, AssetRef>> partMaterials;
        bool castShadows = true;
        bool receiveShadows = true;
        /** @brief Whether the scene's wetness reaches it: off for the floor of a room and for whatever has a roof of its own. */
        bool getsWet = true;
        /** @brief Above nought the model is water, and this is how high its waves are: 1 for a river on a fair day. They move, and what stands round is mirrored in it. */
        float waves = 0.0f;
        float drawDistance = 0.0f;  ///< Farther from the camera than this it is not drawn. 0: always.
        AssetRef farModel;          ///< A simpler model that is drawn in its place beyond `farDistance`.
        float farDistance = 60.0f;
        /**
         * @brief A model that casts the shadow in its place, and is never seen itself.
         *
         * For a tree, whose leaves are pictures with holes: those cast nothing, and its shadow would be that of bare
         * boughs. Or a simpler one, to spare the graphics card. It casts at any distance, whatever `farModel` is;
         * not for what an animation moves.
         */
        AssetRef shadowModel;
    };

    /**
     * @brief A shape one cannot see through: what is wholly behind it is not drawn.
     *
     * For houses and hills. The model is never seen; it is one of few triangles that lies a little within the walls
     * that are, so that nothing which hangs on them is taken for hidden. Each triangle hides from the side its
     * normal points to.
     */
    class Occluder final : public Component
    {
    public:
        static void describe(ComponentType<Occluder>& type);
        AssetRef model;
    };

    /**
     * @brief Plays the animations that came with the model of the `ModelRenderer` beside it.
     *
     * Give `clip` another name, or call `play`, and it goes over to that one within `blend` seconds.
     */
    class ModelAnimation final : public Component
    {
    public:
        static void describe(ComponentType<ModelAnimation>& type);
        std::string clip;  ///< The model's first one when empty.
        /**
         * @brief Another model whose animations this one plays, in place of its own: joints of the same names move alike.
         *
         * So that twenty figures need the walk only once. Joints turn as they do there; only the topmost one that
         * moves from its place there moves here, as much as this figure is larger or smaller.
         */
        AssetRef movesFrom;
        float speed = 1.0f;
        bool loop = true;
        bool playing = true;
        float blend = 0.2f;

        /** @brief From its beginning, also when it is the one that plays. */
        void play(std::string name, bool looping = true);
        /** @brief Whether one that does not loop has come to its end. */
        [[nodiscard]] bool isDone() const;
        /**
         * @brief Plays another over it, on one joint and all below: an arm that waves while the legs walk on.
         *
         * It comes and goes within `blend` seconds, at its own speed of 1 times `speed`. One that does not
         * loop goes by itself. A second one on the same joint takes the place of the first; of two joints of
         * which one is below the other, the one asked for later has the last word.
         */
        void playOver(std::string joint, std::string name, bool looping = false, float speed = 1.0f);
        void stopOver(std::string_view joint);
        /** @brief Until it begins to go. */
        [[nodiscard]] bool isPlayingOver(std::string_view joint) const;
        [[nodiscard]] float time() const { return time_; }
        void setTime(float seconds) { time_ = seconds; }
        /** @brief Seconds of the one that plays; 0 when the model has none of that name. */
        [[nodiscard]] float duration() const;
        /** @brief The names the model has. */
        [[nodiscard]] std::vector<std::string> clips() const;
        /** @brief Where a joint is in the scene since the last frame, for a sword in a hand. */
        [[nodiscard]] std::optional<Studio::WorldTransform> joint(std::string_view name) const;

        /**
         * @brief Turns a joint, and with it all below, by so much on top of whatever plays: a head that looks where the
         * game wants it to.
         *
         * About the axes of the model's file, in which +Y is up, through the joint's own place. It stays so until it is
         * turned otherwise; the game moves it softly, by asking for a little more in every frame. No turn at all lets
         * it go. Of two joints of which one is below the other, the lower one turns with the upper one and then by its own.
         */
        void turnJoint(const std::string& joint, const Quaternion& by);
        /**
         * @brief Moves a joint, and with it all below, by so much on top of whatever plays and of how it is turned: the
         * hips of somebody who falls, while the entity stays on the ground.
         *
         * Along the axes of the model's file and in its measure. It stays so until it is moved otherwise; nought lets it go.
         */
        void moveJoint(const std::string& joint, const Vector3& by);

        /**
         * @brief Gives the model so much of one of its shapes (a glTF morph target): 0 none, 1 all of it.
         *
         * Whatever an animation says about it, until it is let go again. By the name it has in the file.
         */
        void setShape(std::string name, float weight) { set_[std::move(name)] = weight; }
        void releaseShape(const std::string& name) { set_.erase(name); }
        /** @brief The names the model has. */
        [[nodiscard]] std::vector<std::string> shapes() const;
        /** @brief How much of it there was in the last frame; 0 for a name the model does not have. */
        [[nodiscard]] float shape(std::string_view name) const;

        /** @brief The world calls this once per frame, between update and late update. */
        void advance(float seconds);
        /** @brief For the renderer: each node's place in the model, in the frame of its file. */
        [[nodiscard]] const std::vector<Matrix>& places() const { return places_; }
        /** @brief And how much each node has of each of its shapes. */
        [[nodiscard]] const std::vector<std::vector<float>>& weights() const { return weights_; }

    private:
        friend class FollowJoint;
        [[nodiscard]] const Studio::MeshData* model() const;
        [[nodiscard]] const std::vector<Studio::ModelClip>& moves() const;
        [[nodiscard]] const Studio::ModelClip* find(std::string_view name) const;
        [[nodiscard]] std::optional<Studio::ModelNode> node(std::string_view name) const;
        struct Playing { std::string clip; float time = 0.0f; bool loop = true; };
        std::optional<std::string> current_;
        float time_ = 0.0f;
        std::optional<Playing> before_;
        float faded_ = 0.0f;
        std::string missing_;
        struct Over { std::string joint; Playing playing; float speed = 1.0f; float share = 0.0f; bool leaves = false; };
        std::vector<Over> over_;
        std::map<std::string, float> set_;
        std::map<std::string, Quaternion> turned_;  ///< By the joint's name: see `turnJoint`.
        std::map<std::string, Vector3> moved_;      ///< Likewise: see `moveJoint`.
        std::vector<Matrix> places_;
        std::vector<std::vector<float>> weights_;
    };

    /** @brief Keeps the entity at a joint of its parent's `ModelAnimation`. Its scale stays its own. */
    class FollowJoint final : public Component
    {
    public:
        static void describe(ComponentType<FollowJoint>& type);
        std::string joint;
        void follow();
    };

    enum class SpriteFlip { None, Horizontal, Vertical, Both };

    class SpriteRenderer final : public Component
    {
    public:
        static void describe(ComponentType<SpriteRenderer>& type);
        AssetRef texture;
        Rectangle sourceRectangle;  ///< Empty means the whole texture.
        Color tint;
        Vector2 origin;             ///< In texels, from the top left corner.
        float layerDepth = 0.0f;    ///< 0 is in front.
        SpriteFlip flip = SpriteFlip::None;
    };

    enum class TextAlignment { Left, Center, Right };
    enum class TextOrigin { Top, Middle, Bottom };

    /** @brief Words in a font of the project. They lie in the entity's XY plane, as a sprite does. */
    class Text final : public Component
    {
    public:
        static void describe(ComponentType<Text>& type);
        std::string text = "Text";  ///< UTF-8; lines end with "\n".
        AssetRef font;
        float size = 24.0f;         ///< Of the font, in units of the scene.
        Color color;
        TextAlignment alignment = TextAlignment::Left;  ///< What of the text is at the entity: its left, its middle...
        TextOrigin origin = TextOrigin::Top;            ///< and the same from top to bottom.
        float layerDepth = 0.0f;                        ///< Among the sprites; 0 is in front.
        float width = 0.0f;  ///< Longer lines go on in the next one. 0: only "\n" ends a line. In a `UiElement` its box does.
        Color shadow{0, 0, 0, 0};  ///< Round the letters and a little below them, so that they are read before anything. None without alpha.
    };

    /** @brief A place at the edge or in the middle of the window. */
    enum class ScreenAnchor { TopLeft, Top, TopRight, Left, Center, Right, BottomLeft, Bottom, BottomRight };

    /**
     * @brief Shows the sprites and texts of its entity, and of those inside it, on the window instead of
     *        in the scene: a score, a row of hearts.
     *
     * The window counts as kScreenHeight units high whatever its size, and the entity's position is
     * counted from the anchor. Its Y goes the way it goes in the scene.
     */
    class OnScreen final : public Component
    {
    public:
        static constexpr float kScreenHeight = 720.0f;
        static void describe(ComponentType<OnScreen>& type);
        ScreenAnchor anchor = ScreenAnchor::TopLeft;
    };

    class SpriteAnimation final : public Component
    {
    public:
        static void describe(ComponentType<SpriteAnimation>& type);
        AssetRef sheet;
        int frameWidth = 32;
        int frameHeight = 32;
        int sheetColumns = 8;
        std::vector<int> frames;
        std::vector<float> frameDurations;
        float framesPerSecond = 12.0f;
        bool loop = true;

        [[nodiscard]] std::size_t position() const { return position_; }
        [[nodiscard]] bool isPlaying() const { return playing_; }
        void restart() { position_ = 0; elapsed_ = 0.0f; playing_ = true; }
        void advance(float seconds);
        [[nodiscard]] Rectangle frameRectangle() const;

    private:
        [[nodiscard]] float duration(std::size_t position) const;
        std::size_t position_ = 0;
        float elapsed_ = 0.0f;
        bool playing_ = true;
    };

    class Tilemap final : public Component
    {
    public:
        static void describe(ComponentType<Tilemap>& type);
        AssetRef tileSet;
        int tileWidth = 32;
        int tileHeight = 32;
        int sheetColumns = 8;
        int columns = 16;
        int rows = 16;
        std::vector<int> tiles;  ///< Row by row; -1 is empty.
    };

    class AudioSource final : public Component
    {
    public:
        static void describe(ComponentType<AudioSource>& type);
        AssetRef clip;
        bool playOnAwake = false;
        bool loop = false;
        float volume = 1.0f;
        float pan = 0.0f;
        float pitch = 0.0f;
        bool is3D = false;
        /** @brief Which of the player's volumes counts: "volume.Music" of `World::settings()`, say. */
        std::string group = "Sounds";

        void play() { ++playRequests; }
        void stop() { ++stopRequests; }
        // Counted rather than flagged: the audio player compares them with what it has done.
        std::uint32_t playRequests = 0;
        std::uint32_t stopRequests = 0;
    };

    class AudioListener final : public Component
    {
    public:
        static void describe(ComponentType<AudioListener>& type);
        Vector3 velocity;
        float dopplerScale = 1.0f;
    };

    class Tags final : public Component
    {
    public:
        static void describe(ComponentType<Tags>& type);
        std::vector<std::string> tags;
        [[nodiscard]] bool has(std::string_view tag) const;
    };

    class Layer final : public Component
    {
    public:
        std::string layer = "Default";
    };

    /**
     * @brief Many small pictures that begin here, fly, and fade: smoke, sparks, rain, leaves.
     *
     * They face the camera, begin to fly to where the entity's own up is, and collide with nothing. Lengths
     * are in the scene's units. A shot or a hit is `burst` with a short `duration` and `removeWhenDone`.
     */
    class ParticleEmitter final : public Component
    {
    public:
        static void describe(ComponentType<ParticleEmitter>& type);
        AssetRef texture;
        float rate = 30.0f;
        int burst = 0;
        float duration = 0.0f;
        bool removeWhenDone = false;
        int maximum = 1000;
        float lifetime = 1.5f;
        float speed = 2.0f;
        float angle = 20.0f;
        Vector3 area;
        float variation = 0.4f;
        float gravityScale = 0.0f;
        float drag = 0.0f;
        float startSize = 0.2f;
        float endSize = 0.05f;
        Color startColor{255, 255, 255, 255};
        Color endColor{255, 255, 255, 0};
        float spin = 0.0f;
        bool additive = false;
        bool followEntity = false;
        float layerDepth = 0.0f;

        struct Particle
        {
            Vector3 position;  ///< In the scene, or in the entity when it follows that.
            Vector3 velocity;
            float age = 0.0f;
            float life = 1.0f;
            float size = 1.0f;   ///< Times the sizes above.
            float angle = 0.0f;  ///< Radians in the picture.
            float turning = 0.0f;
        };
        [[nodiscard]] const std::vector<Particle>& particles() const { return particles_; }

        /** @brief Lets @p count more begin now. */
        void emit(int count);
        /** @brief Begins again, without any. */
        void restart();
        /** @brief Whether it has stopped and none is left. */
        [[nodiscard]] bool isDone() const;
        /** @brief The world calls this once per frame. */
        void advance(float seconds);

    private:
        [[nodiscard]] float random();
        void add(const Vector3& from, float age);
        void move(Particle& particle, float seconds) const;

        std::vector<Particle> particles_;
        std::uint64_t seed_ = 0;
        float running_ = 0.0f;
        float owed_ = 0.0f;
        bool begun_ = false;
        Vector3 before_;
    };

    /**
     * @brief The shape of an entity, for collisions. What it stands for follows from the entity:
     *
     * With a `RigidBody` on the entity or on one above it, it is part of that body. Without one it is a
     * wall or a floor: it stays where the transform puts it, whatever hits it, and pushes bodies aside
     * when the transform moves.
     *
     * `Behaviour::onCollisionEnter` and `onCollisionExit` are told what touches it, after each fixed step.
     */
    class Collider : public Component
    {
    public:
        Vector3 center;
        bool trigger = false;  ///< Reports, and stops nothing.
        float friction = 0.5f;
        float bounciness = 0.0f;
    };

    class BoxCollider final : public Collider
    {
    public:
        static void describe(ComponentType<BoxCollider>& type);
        Vector3 size{1.0f, 1.0f, 1.0f};
    };

    class SphereCollider final : public Collider
    {
    public:
        static void describe(ComponentType<SphereCollider>& type);
        float radius = 0.5f;
    };

    class CapsuleCollider final : public Collider
    {
    public:
        static void describe(ComponentType<CapsuleCollider>& type);
        float radius = 0.5f;
        float height = 2.0f;  ///< Along Y, with both round ends.
    };

    /** @brief The tiles of the entity's `Tilemap`, as a wall or a floor. */
    class TilemapCollider final : public Collider
    {
    public:
        static void describe(ComponentType<TilemapCollider>& type);
        std::vector<int> solid;  ///< The numbers of the tiles that stop things. Empty: all of them.

        /** @brief What is solid, in the map's own units from its corner, in as few rectangles as rows allow. */
        [[nodiscard]] std::vector<Rectangle> solidAreas() const;
    };

    /**
     * @brief The shape of the model that the entity's `ModelRenderer` shows, as it stands without an animation.
     *
     * The triangles themselves, for ground and buildings; or a convex hull, which also things that move can have.
     */
    class ModelCollider final : public Collider
    {
    public:
        static void describe(ComponentType<ModelCollider>& type);
        bool convex = false;
        AssetRef model;  ///< Of simpler shapes, in place of the one that is seen. It needs no `ModelRenderer` then.

        /** @brief The edges of what is solid, before the Transform's scale. A box in place of very many. */
        [[nodiscard]] const std::vector<std::pair<Vector3, Vector3>>& outline() const;
    };

    /**
     * @brief Makes the entity fall, and be stopped and pushed by the colliders of others.
     *
     * It needs a collider on the entity or below it. After each fixed step it writes the transform. A
     * behaviour steers it by `velocity`, by a force or an impulse; setting the transform puts it
     * elsewhere at once. In a scene whose Y points down, the kind 2D games use, bodies move in the
     * plane of the picture and turn only within it.
     */
    class RigidBody final : public Component
    {
    public:
        static void describe(ComponentType<RigidBody>& type);
        float mass = 1.0f;  ///< Kilograms.
        float gravityScale = 1.0f;
        float drag = 0.0f;
        float angularDrag = 0.05f;
        Vector3 velocity;         ///< Units per second. Read it, or set it.
        Vector3 angularVelocity;  ///< Radians per second about each axis.
        bool freezeRotation = false;
        bool continuous = false;
        /**
         * @brief Moves the transform between two fixed steps as well, up to one step late.
         *
         * `onUpdate` and the picture then see where it is by now, `onFixedUpdate` where the last step left it.
         */
        bool smooth = false;

        /** @brief Pushes during the next fixed step, in kilograms times units per second squared; for `onFixedUpdate`. */
        void addForce(const Vector3& force) { force_ += force; }
        /** @brief One blow, in kilograms times units per second. */
        void addImpulse(const Vector3& impulse) { if (mass > 0.0f) { velocity += impulse * (1.0f / mass); } }
        /** @brief Whether it stood on something when the last fixed step ended. */
        [[nodiscard]] bool onGround() const { return onGround_; }

    private:
        friend class Physics;
        Vector3 force_;
        bool onGround_ = false;
    };

    /**
     * @brief A figure that walks: up stairs and slopes, along walls, on what carries it, and falls when nothing does.
     *
     * Its shape is the colliders of its own entity, a capsule as a rule. A behaviour says each frame where it
     * wants to go; gravity, and what is in the way, are seen to here. Not together with a `RigidBody`.
     */
    class Character final : public Component
    {
    public:
        static void describe(ComponentType<Character>& type);
        float steepest = 50.0f;  ///< Degrees.
        float stepHeight = 0.4f;
        float gravityScale = 1.0f;
        float mass = 70.0f;
        float strength = 0.5f;
        bool smooth = false;  ///< As `RigidBody::smooth`.

        /** @brief How fast it wants to go, in units per second. Up and down count for nothing. It stays until it is changed. */
        Vector3 walk;
        /** @brief Goes up at that speed from the next fixed step on, wherever it is: ask `onGround()` first. */
        void jump(float speed) { jump_ = speed; }

        /** @brief How fast it really went in the last fixed step. */
        [[nodiscard]] const Vector3& velocity() const { return velocity_; }
        /** @brief Whether it stands on what it can walk on. */
        [[nodiscard]] bool onGround() const { return onGround_; }
        /** @brief Of what it stands on or slides down; zero in the air. */
        [[nodiscard]] const Vector3& groundNormal() const { return groundNormal_; }

    private:
        friend class Physics;
        std::optional<float> jump_;
        Vector3 velocity_, groundNormal_;
        bool onGround_ = false;
    };

    enum class JointKind { Hinge, Ball, Fixed, Slider, Distance };

    /**
     * @brief Holds the body that the entity is part of to another: a door, a chain, a rope, a wheel, a lift.
     *
     * An entity has one; for more, give it children with a `Joint` each. What a behaviour changes counts
     * from the next fixed step.
     */
    class Joint final : public Component
    {
    public:
        static void describe(ComponentType<Joint>& type);
        JointKind kind = JointKind::Hinge;
        EntityRef other;      ///< Needs a collider or a `RigidBody`. Not set: the place where this is now.
        Vector3 anchor;       ///< On this entity, before the Transform's scale.
        Vector3 otherAnchor;  ///< Of a Distance: on the other entity, or from this one's position when there is none.
        Vector3 axis{0.0f, 1.0f, 0.0f};
        bool limited = false;
        float lowest = 0.0f;
        float highest = 90.0f;
        float motorSpeed = 0.0f;
        float motorForce = 0.0f;
        float spring = 0.0f;  ///< Swings per second.
        float damping = 0.5f;
        float breakForce = 0.0f;  ///< As `RigidBody::addForce` counts.
        bool collide = false;

        /** @brief How far from where it began: degrees of a Hinge, units of a Slider. */
        [[nodiscard]] float position() const { return position_; }
        [[nodiscard]] bool isBroken() const { return broken_; }
        /** @brief Holds again, as the two are now. */
        void mend() { broken_ = false; }

    private:
        friend class Physics;
        float position_ = 0.0f;
        bool broken_ = false;
    };

    /**
     * @brief Makes the `RigidBody` of its entity a vehicle that rolls on the `Wheel`s below it.
     *
     * It drives to where the entity looks (`Transform::forward()`), in a flat world to the entity's right.
     * A behaviour sets the four pedals and wheels of the driver; they stay until they are changed.
     */
    class Vehicle final : public Component
    {
    public:
        static void describe(ComponentType<Vehicle>& type);
        float topSpeed = 30.0f;      ///< Units per second, forwards. Backwards it reaches a quarter.
        float acceleration = 8.0f;   ///< Units per second squared, in the first gear.
        float braking = 10.0f;       ///< Units per second squared, if the tyres hold.
        Vector3 centerOfMass;        ///< From the middle of the colliders, before the Transform's scale.
        float steepestLean = 180.0f; ///< Degrees.

        float throttle = 0.0f;   ///< -1 backwards to 1 forwards. Against the way it rolls, it brakes first.
        float steering = 0.0f;   ///< -1 left to 1 right.
        float brake = 0.0f;      ///< 0 to 1.
        float handBrake = 0.0f;  ///< 0 to 1, for the wheels that have one.

        /**
         * @brief Whether the driver changes gears: then `shift` is the gear and `clutch` the pedal, and nothing shifts by itself.
         *
         * `throttle` is then the gas and nothing else: it drives the way the gear goes, backwards in reverse, and it
         * does not brake against the way the vehicle rolls. In no gear, or with the pedal down, the engine only turns.
         * These three are the game's to set while it runs; a scene does not hold them.
         */
        bool manual = false;
        int shift = 1;        ///< -1 backwards, 0 none, 1 to 5.
        float clutch = 0.0f;  ///< 0: the engine drives. 1: the pedal is down, and it does not.

        /** @brief Forwards, in units per second; negative when it rolls backwards. */
        [[nodiscard]] float speed() const { return speed_; }
        /** @brief How fast the engine turns: 0 when idle, 1 at most. For its sound. */
        [[nodiscard]] float engine() const { return engine_; }
        /** @brief -1 backwards, 0 none, and up to 5. It shifts by itself unless `manual` is set. */
        [[nodiscard]] int gear() const { return gear_; }

    private:
        friend class Physics;
        float speed_ = 0.0f, engine_ = 0.0f;
        int gear_ = 0;
    };

    /**
     * @brief A wheel of the `Vehicle` above it, sprung, and with a tyre.
     *
     * Where the entity is put is where the wheel is when the vehicle stands on level ground. The game turns,
     * steers and lifts the entity, and whatever is below it. A wheel needs no collider; those on it and below
     * it are left out.
     */
    class Wheel final : public Component
    {
    public:
        static void describe(ComponentType<Wheel>& type);
        float radius = 0.35f;  ///< Before the Transform's scale, as the width.
        float width = 0.2f;
        float steer = 0.0f;    ///< Degrees at most. Negative turns the other way, as rear wheels do.
        bool driven = true;
        bool handBrake = false;
        float grip = 1.0f;
        float travel = 0.15f;  ///< Units, up and down.
        float spring = 1.8f;   ///< Swings per second.
        float damping = 0.5f;

        [[nodiscard]] bool onGround() const { return onGround_; }
        /** @brief Where it touches the ground, as long as it does. */
        [[nodiscard]] const Vector3& groundPoint() const { return groundPoint_; }
        /** @brief How fast the tyre slides over the ground, in units per second; for smoke and squealing. */
        [[nodiscard]] float sliding() const { return sliding_; }

        struct Size { float radius, width; Vector3 axle; };
        /** @brief In the world, with its scale; only as it stands before the game turned it. */
        [[nodiscard]] Size size() const;

    private:
        friend class Physics;
        bool onGround_ = false;
        Vector3 groundPoint_;
        float sliding_ = 0.0f;
    };

    void registerLibraryComponents(ComponentTypes& types);
}
