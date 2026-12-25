// SPDX-License-Identifier: MS-PL
#include "CNA/Gameplay/Components.hpp"
#include "CNA/Gameplay/Sequence.hpp"
#include "CNA/Gameplay/Ui.hpp"
#include "CNA/Gameplay/World.hpp"

#include "CNA/Studio/Scene/BuiltinComponents.hpp"

#include <algorithm>

namespace CNA::Gameplay
{
    namespace Ids = Studio::BuiltinComponentIds;

    /** @brief A material per named part: a list of `{part, material}` structures in the file. */
    template <>
    struct PropertyCodec<std::pair<std::string, AssetRef>>
    {
        static constexpr PropertyType kType = PropertyType::Structure;
        static PropertyValue encode(const std::pair<std::string, AssetRef>& value)
        {
            PropertyValue::StructureValue entry;
            entry.set("part", PropertyValue{value.first});
            entry.set("material", PropertyCodec<AssetRef>::encode(value.second));
            return PropertyValue{std::move(entry)};
        }
        static bool decode(const PropertyValue& value, std::pair<std::string, AssetRef>& out)
        {
            if (value.getType() != kType) { return false; }
            const auto entry = value.get<PropertyValue::StructureValue>();
            const PropertyValue* part = entry.find("part");
            const PropertyValue* material = entry.find("material");
            return part != nullptr && material != nullptr && PropertyCodec<std::string>::decode(*part, out.first)
                && PropertyCodec<AssetRef>::decode(*material, out.second);
        }
    };


    // Only names are given here. Labels, ranges and tooltips of these types come from
    // `Studio::registerBuiltinComponents`, which predates this library; ComponentTests.cpp checks
    // that both agree on every name, type and default.
    void Camera::describe(ComponentType<Camera>& type)
    {
        type.enumField("projection", &Camera::projection,
                       {{"Orthographic", ProjectionKind::Orthographic}, {"Perspective", ProjectionKind::Perspective}});
        type.field("orthographicSize", &Camera::orthographicSize);
        type.field("fieldOfView", &Camera::fieldOfView).range(1, 179);
        type.field("nearPlane", &Camera::nearPlane);
        type.field("farPlane", &Camera::farPlane);
        type.field("clearColor", &Camera::clearColor);
        type.field("isPrimary", &Camera::isPrimary);
    }

    void Light::describe(ComponentType<Light>& type)
    {
        type.enumField("kind", &Light::kind,
                       {{"Directional", LightKind::Directional}, {"Point", LightKind::Point}, {"Spot", LightKind::Spot}});
        type.field("color", &Light::color);
        type.field("intensity", &Light::intensity);
        type.field("range", &Light::range);
        type.field("innerAngle", &Light::innerAngle).range(0, 89);
        type.field("outerAngle", &Light::outerAngle).range(0, 89);
        type.field("drawDistance", &Light::drawDistance).tooltip("Farther from the camera than this it gives no light. 0: always.");
    }

    void SceneInclude::describe(ComponentType<SceneInclude>& type)
    {
        type.label("Scene Include").category("Core");
        type.field("scene", &SceneInclude::scene).tooltip("A scene of the project that is part of this one, such as \"Scenes/City.cnascene\".");
    }

    void MeshRenderer::describe(ComponentType<MeshRenderer>& type)
    {
        type.label("Mesh Renderer").category("Rendering (3D)");
        type.enumField("shape", &MeshRenderer::shape,
                       {{"Box", PrimitiveShape::Box}, {"Sphere", PrimitiveShape::Sphere},
                        {"Cylinder", PrimitiveShape::Cylinder}, {"Plane", PrimitiveShape::Plane}})
            .tooltip("A solid of size 1. The Transform's scale makes it larger.");
        type.field("color", &MeshRenderer::color).tooltip("Multiplies the material's colour.");
        type.field("material", &MeshRenderer::material).asset("Material").tooltip("Optional. Plain white without one.");
        type.field("castShadows", &MeshRenderer::castShadows);
    }

    void Occluder::describe(ComponentType<Occluder>& type)
    {
        type.label("Occluder").category("Rendering (3D)");
        type.field("model", &Occluder::model).asset("Model").tooltip("A shape of few triangles that lies within the walls one sees. What is wholly behind it is not drawn, and costs nothing.");
    }

    void ModelRenderer::describe(ComponentType<ModelRenderer>& type)
    {
        type.field("model", &ModelRenderer::model).asset("Model");
        type.field("material", &ModelRenderer::material).asset("Material");
        type.field("materials", &ModelRenderer::partMaterials);
        type.field("castShadows", &ModelRenderer::castShadows);
        type.field("receiveShadows", &ModelRenderer::receiveShadows);
        type.field("getsWet", &ModelRenderer::getsWet);
        type.field("waves", &ModelRenderer::waves);
        type.field("drawDistance", &ModelRenderer::drawDistance);
        type.field("farModel", &ModelRenderer::farModel).asset("Model");
        type.field("farDistance", &ModelRenderer::farDistance);
        type.field("shadowModel", &ModelRenderer::shadowModel).asset("Model");
    }

    void SpriteRenderer::describe(ComponentType<SpriteRenderer>& type)
    {
        type.field("texture", &SpriteRenderer::texture).asset("Texture2D");
        type.field("sourceRectangle", &SpriteRenderer::sourceRectangle);
        type.field("tint", &SpriteRenderer::tint);
        type.field("origin", &SpriteRenderer::origin);
        type.field("layerDepth", &SpriteRenderer::layerDepth).range(0, 1);
        type.enumField("spriteEffects", &SpriteRenderer::flip,
                       {{"None", SpriteFlip::None}, {"FlipHorizontally", SpriteFlip::Horizontal},
                        {"FlipVertically", SpriteFlip::Vertical}, {"FlipBoth", SpriteFlip::Both}});
    }

    void Text::describe(ComponentType<Text>& type)
    {
        type.field("text", &Text::text);
        type.field("font", &Text::font).asset("Font");
        type.field("size", &Text::size);
        type.field("color", &Text::color);
        type.enumField("alignment", &Text::alignment, {{"Left", TextAlignment::Left}, {"Center", TextAlignment::Center}, {"Right", TextAlignment::Right}});
        type.enumField("origin", &Text::origin, {{"Top", TextOrigin::Top}, {"Middle", TextOrigin::Middle}, {"Bottom", TextOrigin::Bottom}});
        type.field("layerDepth", &Text::layerDepth).range(0, 1);
        type.field("width", &Text::width);
        type.field("shadow", &Text::shadow).tooltip("A soft edge round the letters, so that they can be read before anything. Alpha is how strong it is.");
    }

    void OnScreen::describe(ComponentType<OnScreen>& type)
    {
        type.enumField("anchor", &OnScreen::anchor,
                       {{"TopLeft", ScreenAnchor::TopLeft}, {"Top", ScreenAnchor::Top}, {"TopRight", ScreenAnchor::TopRight},
                        {"Left", ScreenAnchor::Left}, {"Center", ScreenAnchor::Center}, {"Right", ScreenAnchor::Right},
                        {"BottomLeft", ScreenAnchor::BottomLeft}, {"Bottom", ScreenAnchor::Bottom}, {"BottomRight", ScreenAnchor::BottomRight}});
    }

    void SpriteAnimation::describe(ComponentType<SpriteAnimation>& type)
    {
        type.field("sheet", &SpriteAnimation::sheet).asset("Texture2D");
        type.field("frameWidth", &SpriteAnimation::frameWidth);
        type.field("frameHeight", &SpriteAnimation::frameHeight);
        type.field("sheetColumns", &SpriteAnimation::sheetColumns);
        type.field("frames", &SpriteAnimation::frames);
        type.field("frameDurations", &SpriteAnimation::frameDurations);
        type.field("framesPerSecond", &SpriteAnimation::framesPerSecond);
        type.field("loop", &SpriteAnimation::loop);
    }

    float SpriteAnimation::duration(std::size_t position) const
    {
        if (frameDurations.size() == frames.size() && frameDurations[position] > 0.0f) { return frameDurations[position]; }
        return framesPerSecond > 0.0f ? 1.0f / framesPerSecond : 0.0f;
    }

    void SpriteAnimation::advance(float seconds)
    {
        if (!playing_ || frames.empty()) { return; }
        position_ = std::min(position_, frames.size() - 1);
        elapsed_ += seconds;
        // At most once around: a long pause must not turn into a long loop.
        for (std::size_t i = 0; i <= frames.size(); ++i)
        {
            const float held = duration(position_);
            if (held <= 0.0f || elapsed_ < held) { return; }
            elapsed_ -= held;
            if (position_ + 1 < frames.size()) { ++position_; }
            else if (loop) { position_ = 0; }
            else { playing_ = false; elapsed_ = 0.0f; return; }
        }
        elapsed_ = 0.0f;
    }

    Rectangle SpriteAnimation::frameRectangle() const
    {
        if (frames.empty() || frameWidth <= 0 || frameHeight <= 0 || sheetColumns <= 0) { return {}; }
        const int frame = frames[std::min(position_, frames.size() - 1)];
        if (frame < 0) { return {}; }
        return {frame % sheetColumns * frameWidth, frame / sheetColumns * frameHeight, frameWidth, frameHeight};
    }

    void Tilemap::describe(ComponentType<Tilemap>& type)
    {
        type.field("tileSet", &Tilemap::tileSet).asset("Texture2D");
        type.field("tileWidth", &Tilemap::tileWidth);
        type.field("tileHeight", &Tilemap::tileHeight);
        type.field("sheetColumns", &Tilemap::sheetColumns);
        type.field("columns", &Tilemap::columns);
        type.field("rows", &Tilemap::rows);
        type.field("tiles", &Tilemap::tiles);
    }

    void AudioSource::describe(ComponentType<AudioSource>& type)
    {
        type.field("clip", &AudioSource::clip).asset("SoundEffect");
        type.field("playOnAwake", &AudioSource::playOnAwake);
        type.field("loop", &AudioSource::loop);
        type.field("volume", &AudioSource::volume).range(0, 1);
        type.field("pan", &AudioSource::pan).range(-1, 1);
        type.field("pitch", &AudioSource::pitch).range(-1, 1);
        type.field("is3D", &AudioSource::is3D);
        type.field("group", &AudioSource::group);
    }

    void AudioListener::describe(ComponentType<AudioListener>& type)
    {
        type.field("velocity", &AudioListener::velocity);
        type.field("dopplerScale", &AudioListener::dopplerScale);
    }

    void Tags::describe(ComponentType<Tags>& type) { type.field("tags", &Tags::tags); }
    bool Tags::has(std::string_view tag) const { return std::ranges::find(tags, tag) != tags.end(); }

    namespace
    {
        template <typename T>
        void describeCollider(ComponentType<T>& type)
        {
            type.field("center", &T::center).tooltip("Offset from the entity's position.");
            type.field("trigger", &T::trigger).tooltip("Only reports what touches it and stops nothing.");
            type.field("friction", &T::friction).tooltip("0 slides as on ice.");
            type.field("bounciness", &T::bounciness).range(0, 1).tooltip("1 bounces back as fast as it came.");
        }
    }

    void BoxCollider::describe(ComponentType<BoxCollider>& type)
    {
        type.label("Box Collider").category("Physics");
        type.field("size", &BoxCollider::size).tooltip("Before the Transform's scale.");
        describeCollider(type);
    }

    void SphereCollider::describe(ComponentType<SphereCollider>& type)
    {
        type.label("Sphere Collider").category("Physics");
        type.field("radius", &SphereCollider::radius).tooltip("Before the Transform's scale.");
        describeCollider(type);
    }

    void CapsuleCollider::describe(ComponentType<CapsuleCollider>& type)
    {
        type.label("Capsule Collider").category("Physics");
        type.field("radius", &CapsuleCollider::radius).tooltip("Before the Transform's scale.");
        type.field("height", &CapsuleCollider::height).tooltip("Along Y, with both round ends.");
        describeCollider(type);
    }

    void TilemapCollider::describe(ComponentType<TilemapCollider>& type)
    {
        type.label("Tilemap Collider").category("Physics");
        type.field("solid", &TilemapCollider::solid).label("Solid Tiles").tooltip("The numbers of the tiles that stop things, counted along the sheet from 0. All when there are none here.");
        describeCollider(type);
    }

    void ModelCollider::describe(ComponentType<ModelCollider>& type)
    {
        type.label("Model Collider").category("Physics");
        type.field("convex", &ModelCollider::convex)
            .tooltip("A hull round the model that leaves out its hollows. What has a Rigid Body, a trigger, and everything in a 2D scene gets one anyway.");
        type.field("model", &ModelCollider::model).asset("Model").tooltip("One of simpler shapes, in place of the one that is seen. Without a Model Renderer it is all there is.");
        describeCollider(type);
    }

    std::vector<Rectangle> TilemapCollider::solidAreas() const
    {
        const Tilemap* map = entity().get<Tilemap>();
        if (map == nullptr || map->columns <= 0 || map->rows <= 0 || map->tileWidth <= 0 || map->tileHeight <= 0) { return {}; }
        const auto isSolid = [&](int column, int row) {
            const std::size_t at = static_cast<std::size_t>(row) * static_cast<std::size_t>(map->columns) + static_cast<std::size_t>(column);
            if (at >= map->tiles.size() || map->tiles[at] < 0) { return false; }
            return solid.empty() || std::ranges::find(solid, map->tiles[at]) != solid.end();
        };
        std::vector<Rectangle> done;
        std::vector<Rectangle> open;  // Those that reach down to the row before.
        for (int row = 0; row <= map->rows; ++row)
        {
            std::vector<Rectangle> next;
            for (int column = 0; row < map->rows && column < map->columns; ++column)
            {
                if (!isSolid(column, row)) { continue; }
                const int first = column;
                while (column < map->columns && isSolid(column, row)) { ++column; }
                const auto above = std::ranges::find_if(open, [&](const Rectangle& area) { return area.x == first && area.width == column - first; });
                if (above == open.end()) { next.push_back({first, row, column - first, 1}); continue; }
                next.push_back({above->x, above->y, above->width, above->height + 1});
                open.erase(above);
            }
            done.insert(done.end(), open.begin(), open.end());
            open = std::move(next);
        }
        for (Rectangle& area : done)
        {
            area = {area.x * map->tileWidth, area.y * map->tileHeight, area.width * map->tileWidth, area.height * map->tileHeight};
        }
        return done;
    }

    void RigidBody::describe(ComponentType<RigidBody>& type)
    {
        type.label("Rigid Body").category("Physics");
        type.field("mass", &RigidBody::mass).tooltip("In kilograms, whatever its size.");
        type.field("gravityScale", &RigidBody::gravityScale).tooltip("0 floats, -1 falls upwards.");
        type.field("drag", &RigidBody::drag).tooltip("How much the air slows it.");
        type.field("angularDrag", &RigidBody::angularDrag).tooltip("How much the air slows its turning.");
        type.field("velocity", &RigidBody::velocity).tooltip("Units per second. Here, what it begins with.");
        type.field("angularVelocity", &RigidBody::angularVelocity).tooltip("Radians per second about each axis.");
        type.field("freezeRotation", &RigidBody::freezeRotation).tooltip("It moves but never turns, as a walking figure.");
        type.field("continuous", &RigidBody::continuous).tooltip("For small, fast things that would pass through walls.");
        type.field("smooth", &RigidBody::smooth)
            .tooltip("Moves it between two fixed steps too, for screens that do not show 60 pictures a second. It is then up to one step late.");
    }

    void Character::describe(ComponentType<Character>& type)
    {
        type.category("Physics");
        type.field("steepest", &Character::steepest).range(0.0f, 89.0f).tooltip("Degrees of a slope it can still walk on. It slides down what is steeper.");
        type.field("stepHeight", &Character::stepHeight).tooltip("How high a stair it walks up, and down without leaving the ground.");
        type.field("gravityScale", &Character::gravityScale).tooltip("0 floats, -1 falls upwards.");
        type.field("mass", &Character::mass).tooltip("In kilograms: how heavily it stands on what can move.");
        type.field("strength", &Character::strength).tooltip("How hard it pushes bodies out of its way, measured by its own weight. 0 pushes nothing.");
        type.field("smooth", &Character::smooth)
            .tooltip("Moves it between two fixed steps too, for screens that do not show 60 pictures a second. It is then up to one step late.");
    }

    void Joint::describe(ComponentType<Joint>& type)
    {
        type.category("Physics");
        type.enumField("kind", &Joint::kind, {{"Hinge", JointKind::Hinge}, {"Ball", JointKind::Ball}, {"Fixed", JointKind::Fixed}, {"Slider", JointKind::Slider}, {"Distance", JointKind::Distance}})
            .tooltip("What it lets the entity do: turn about the axis, turn any way, nothing, move along the axis, or keep its distance.");
        type.field("other", &Joint::other).label("Joined To").tooltip("What it is joined to, which needs a collider or a Rigid Body. Nothing: the place where it is when the game begins.");
        type.field("anchor", &Joint::anchor).tooltip("Where on this entity, from its position.");
        type.field("otherAnchor", &Joint::otherAnchor).tooltip("Of a Distance: where on the other, from its position.");
        type.field("axis", &Joint::axis).tooltip("What a Hinge turns about and a Slider moves along, as the entity is turned. A Hinge in a 2D scene turns in the picture.");
        type.field("limited", &Joint::limited).tooltip("Not further than from Lowest to Highest. A Distance without limits stays as long as it is.");
        type.field("lowest", &Joint::lowest).tooltip("Degrees of a Hinge and units of a Slider from where it begins, or the shortest Distance.");
        type.field("highest", &Joint::highest).tooltip("Degrees of a Hinge and units of a Slider from where it begins, or the longest Distance.");
        type.field("motorSpeed", &Joint::motorSpeed).tooltip("Degrees or units per second that a Hinge or a Slider is driven at.");
        type.field("motorForce", &Joint::motorForce).tooltip("How strongly at most. 0 is no motor; with a speed of 0 it brakes.");
        type.field("spring", &Joint::spring).tooltip("How often a second it swings back from its limits or its length. 0 is hard.");
        type.field("damping", &Joint::damping).range(0, 1).tooltip("How soon the spring comes to rest: 0 never, 1 without swinging.");
        type.field("breakForce", &Joint::breakForce).tooltip("It breaks when it has to hold more than this. 0 never does.");
        type.field("collide", &Joint::collide).tooltip("Whether the two still touch each other.");
    }

    void Vehicle::describe(ComponentType<Vehicle>& type)
    {
        type.category("Physics");
        type.field("topSpeed", &Vehicle::topSpeed).tooltip("Units per second on level ground. Backwards it reaches a quarter of it.");
        type.field("acceleration", &Vehicle::acceleration).tooltip("How much faster it gets in a second at the start, whatever its mass. Tyres that slip give less.");
        type.field("braking", &Vehicle::braking).tooltip("How much slower the brakes make it in a second. Tyres that slip give less.");
        type.field("centerOfMass", &Vehicle::centerOfMass).tooltip("Where its weight is, from the middle of its colliders. The lower, the harder it is to tip over.");
        type.field("steepestLean", &Vehicle::steepestLean).range(0.0f, 180.0f).tooltip("Degrees it can lean at most. 180 lets it roll over.");
    }

    void Wheel::describe(ComponentType<Wheel>& type)
    {
        type.category("Physics");
        type.field("radius", &Wheel::radius).tooltip("Before the Transform's scale.");
        type.field("width", &Wheel::width).tooltip("Before the Transform's scale.");
        type.field("steer", &Wheel::steer).range(-80.0f, 80.0f).tooltip("Degrees it turns to a side at most. 0 does not steer, and less than 0 steers the other way.");
        type.field("driven", &Wheel::driven).tooltip("Whether the engine turns it.");
        type.field("handBrake", &Wheel::handBrake).tooltip("Whether the hand brake locks it.");
        type.field("grip", &Wheel::grip).tooltip("How well the tyre holds. The friction of the ground's collider counts as well.");
        type.field("travel", &Wheel::travel).tooltip("How far it can move up and down from where it stands.");
        type.field("spring", &Wheel::spring).tooltip("How often a second the vehicle would swing on it: 1 is soft, 3 is hard.");
        type.field("damping", &Wheel::damping).range(0.0f, 1.0f).tooltip("How soon the spring comes to rest: 0 never, 1 without swinging.");
    }

    Wheel::Size Wheel::size() const
    {
        const Entity* above = &entity();
        while (above->parent() != nullptr && above->get<Vehicle>() == nullptr) { above = above->parent(); }
        const Studio::WorldTransform at = entity().transform().world();
        const Vector3 axle = rotate(above->transform().world().rotation, entity().world().isYUp() ? Vector3{1, 0, 0} : Vector3{0, 0, 1});
        // Which axis of its own that is, a cylinder on its side having it along Y.
        const Vector3 own = rotate(Quaternion{-at.rotation.x, -at.rotation.y, -at.rotation.z, at.rotation.w}, axle);
        const float x = std::fabs(at.scale.x), y = std::fabs(at.scale.y), z = std::fabs(at.scale.z);
        const float along = std::max({std::fabs(own.x), std::fabs(own.y), std::fabs(own.z)});
        const auto [across, wide] = along == std::fabs(own.x) ? std::pair{std::max(y, z), x} : along == std::fabs(own.y) ? std::pair{std::max(x, z), y} : std::pair{std::max(x, y), z};
        return {std::fabs(radius) * across, std::fabs(width) * wide, axle};
    }

    void registerLibraryComponents(ComponentTypes& types)
    {
        types.add<Camera>(Ids::kCamera);
        types.add<Light>(Ids::kLight);
        types.add<MeshRenderer>(Ids::kMeshRenderer);
        types.add<ModelRenderer>(Ids::kModelRenderer);
        types.add<Occluder>(Ids::kOccluder);
        types.add<SpriteRenderer>(Ids::kSpriteRenderer);
        types.add<Text>(Ids::kText);
        types.add<OnScreen>(Ids::kOnScreen);
        types.add<UiElement>(Ids::kUiElement);
        types.add<UiLayout>(Ids::kUiLayout);
        types.add<UiImage>(Ids::kUiImage);
        types.add<UiButton>(Ids::kUiButton);
        types.add<UiToggle>(Ids::kUiToggle);
        types.add<UiSlider>(Ids::kUiSlider);
        types.add<UiProgress>(Ids::kUiProgress);
        types.add<UiTextInput>(Ids::kUiTextInput);
        types.add<SpriteAnimation>(Ids::kSpriteAnimation);
        types.add<Tilemap>(Ids::kTilemap);
        types.add<AudioSource>(Ids::kAudioSource);
        types.add<AudioListener>(Ids::kAudioListener);
        types.add<Tags>(Ids::kTags);
        types.add<Sequence>(Ids::kSequence);
        types.add<Trigger>(Ids::kTrigger);
        types.add<ModelAnimation>(Ids::kModelAnimation);
        types.add<FollowJoint>(Ids::kFollowJoint);
        types.add<SceneInclude>(Ids::kSceneInclude);
        types.add<ParticleEmitter>(Ids::kParticleEmitter);
        types.add<BoxCollider>(Ids::kBoxCollider);
        types.add<SphereCollider>(Ids::kSphereCollider);
        types.add<CapsuleCollider>(Ids::kCapsuleCollider);
        types.add<TilemapCollider>(Ids::kTilemapCollider);
        types.add<ModelCollider>(Ids::kModelCollider);
        types.add<RigidBody>(Ids::kRigidBody);
        types.add<Character>(Ids::kCharacter);
        types.add<Joint>(Ids::kJoint);
        types.add<Vehicle>(Ids::kVehicle);
        types.add<Wheel>(Ids::kWheel);

        // Which layers exist is the project's business, so no option list can be written here.
        ComponentTypeInfo layer;
        layer.descriptor.typeId = Ids::kLayer;
        layer.descriptor.displayName = "Layer";
        layer.descriptor.category = "Core";
        layer.create = [] { return std::make_unique<Layer>(); };
        layer.cppType = &typeid(Layer);
        PropertyDescriptor name;
        name.name = "layer";
        name.displayName = "Layer";
        name.type = PropertyType::Enum;
        name.defaultValue = PropertyValue{PropertyValue::EnumValue{Studio::kDefaultLayerName}};
        layer.descriptor.properties.push_back(std::move(name));
        FieldBinding binding;
        binding.read = [](const Component& c) {
            return PropertyValue{PropertyValue::EnumValue{static_cast<const Layer&>(c).layer}};
        };
        binding.write = [](Component& c, const PropertyValue& value) {
            if (value.getType() != PropertyType::Enum) { return false; }
            static_cast<Layer&>(c).layer = value.get<PropertyValue::EnumValue>().name;
            return true;
        };
        layer.fields.push_back(std::move(binding));
        types.add(std::move(layer));

        types.markAllBuiltIn();
    }
}
