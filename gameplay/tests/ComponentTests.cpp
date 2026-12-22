// SPDX-License-Identifier: MS-PL
#include "TestHarness.hpp"

#include "CNA/Gameplay/ComponentMetadata.hpp"
#include "CNA/Gameplay/Components.hpp"
#include "CNA/Gameplay/PrimitiveMesh.hpp"
#include "CNA/Studio/Scene/BuiltinComponents.hpp"

using namespace CNA::Gameplay;

namespace
{
    enum class Mode { Walk, Swim };
    class Everything final : public Behaviour
    {
    public:
        static void describe(ComponentType<Everything>& type)
        {
            type.label("Every Thing").category("Tests");
            type.field("speed", &Everything::speed).range(0, 50).tooltip("Units per second.").formerly("velocity");
            type.field("lives", &Everything::lives);
            type.field("label", &Everything::label);
            type.enumField("mode", &Everything::mode, {{"Walk", Mode::Walk}, {"Swim", Mode::Swim}});
            type.field("target", &Everything::target);
            type.field("bullet", &Everything::bullet).asset("Prefab");
            type.field("path", &Everything::path);
            type.field("active", &Everything::active);
        }
        float speed = 5.5f;
        std::uint8_t lives = 3;
        std::string label = "x";
        Mode mode = Mode::Swim;
        EntityRef target;
        AssetRef bullet;
        std::vector<Vector3> path{{1, 2, 3}};
        bool active = true;
    };
    CNA_GAMEPLAY_COMPONENT(Everything, "Test.Everything")
}

CNA_STUDIO_TEST(OneDeclarationGivesDescriptorDefaultsAndBinding)
{
    const ComponentTypes types = ComponentTypes::withRegistered();
    CNA_STUDIO_EXPECT(types.problems().empty());
    const ComponentTypeInfo* type = types.find("Test.Everything");
    CNA_STUDIO_EXPECT(type != nullptr);
    if (type == nullptr) { return; }
    CNA_STUDIO_EXPECT_EQ(type->descriptor.properties[0].defaultValue.get<float>(), 5.5f);
    CNA_STUDIO_EXPECT_EQ(type->descriptor.properties[0].displayName, std::string{"Speed"});
    CNA_STUDIO_EXPECT_EQ(type->descriptor.properties[0].maximum, 50.0);
    CNA_STUDIO_EXPECT_EQ(type->descriptor.properties[3].defaultValue.get<PropertyValue::EnumValue>().name, std::string{"Swim"});

    Everything object;
    CNA_STUDIO_EXPECT_EQ(type->setField(object, "velocity", PropertyValue{7.0f}), std::string{});
    CNA_STUDIO_EXPECT_EQ(object.speed, 7.0f);
    CNA_STUDIO_EXPECT_EQ(type->setField(object, "speed", PropertyValue{9}), std::string{});
    CNA_STUDIO_EXPECT_EQ(object.speed, 9.0f);
    CNA_STUDIO_EXPECT_EQ(type->setField(object, "mode", PropertyValue{PropertyValue::EnumValue{"Walk"}}), std::string{});
    CNA_STUDIO_EXPECT(object.mode == Mode::Walk);
    // Refused, and the field keeps what it had.
    CNA_STUDIO_EXPECT(!type->setField(object, "lives", PropertyValue{300}).empty());
    CNA_STUDIO_EXPECT(!type->setField(object, "mode", PropertyValue{PropertyValue::EnumValue{"Fly"}}).empty());
    CNA_STUDIO_EXPECT(!type->setField(object, "nothing", PropertyValue{1}).empty());
    CNA_STUDIO_EXPECT(object.lives == 3 && object.mode == Mode::Walk);
}

CNA_STUDIO_TEST(MetadataSurvivesTheTripToStudio)
{
    const ComponentTypes types = ComponentTypes::withRegistered();
    const std::string text = CNA::Studio::Json::write(componentMetadataToJson(types));
    const ComponentMetadata read = componentMetadataFromJson(CNA::Studio::Json::parse(text).value);
    CNA_STUDIO_EXPECT_EQ(read.error, std::string{});
    CNA_STUDIO_EXPECT_EQ(read.components.size(), std::size_t{1});  // The library's own are left out.
    if (read.components.empty()) { return; }
    const auto& before = types.find("Test.Everything")->descriptor;
    const auto& after = read.components.front();
    CNA_STUDIO_EXPECT(after.typeId == before.typeId && after.category == before.category && after.displayName == before.displayName);
    CNA_STUDIO_EXPECT_EQ(after.properties.size(), before.properties.size());
    for (std::size_t i = 0; i < after.properties.size(); ++i)
    {
        const PropertyDescriptor& a = after.properties[i];
        const PropertyDescriptor& b = before.properties[i];
        CNA_STUDIO_EXPECT(a.name == b.name && a.type == b.type && a.defaultValue == b.defaultValue && a.minimum == b.minimum
                          && a.maximum == b.maximum && a.enumOptions == b.enumOptions && a.assetType == b.assetType
                          && a.tooltip == b.tooltip && a.formerNames == b.formerNames && a.elementType == b.elementType);
    }

    auto future = componentMetadataToJson(types);
    future.set("metadataVersion", CNA::Studio::JsonValue{kComponentMetadataVersion + 1});
    CNA_STUDIO_EXPECT(!componentMetadataFromJson(future).error.empty());
}

CNA_STUDIO_TEST(LibraryComponentsMatchTheEditorsDescriptors)
{
    CNA::Studio::ComponentRegistry registry;
    CNA::Studio::registerBuiltinComponents(registry);
    const ComponentTypes types;
    for (const std::string& id : registry.getTypeIds())
    {
        if (id == CNA::Studio::BuiltinComponentIds::kTransform) { continue; }
        const ComponentTypeInfo* type = types.find(id);
        if (type == nullptr) { CnaStudioTest::reportFailure(__FILE__, __LINE__, "the runtime does not know " + id); continue; }
        const auto& editor = *registry.find(id);
        CNA_STUDIO_EXPECT_EQ(type->descriptor.properties.size(), editor.properties.size());
        for (const PropertyDescriptor& property : editor.properties)
        {
            const PropertyDescriptor* mine = type->descriptor.findProperty(property.name);
            if (mine == nullptr || mine->type != property.type || !(mine->defaultValue == property.defaultValue)
                || (property.type == PropertyType::Enum && id != CNA::Studio::BuiltinComponentIds::kLayer
                    && mine->enumOptions != property.enumOptions))
            {
                CnaStudioTest::reportFailure(__FILE__, __LINE__, id + "." + property.name + " differs from the editor's");
            }
        }
    }
    CNA_STUDIO_EXPECT_EQ(types.all().size() + 1, registry.getCount());
}

CNA_STUDIO_TEST(TwoTypesWithOneIdAreAProblem)
{
    ComponentTypes types;
    types.add<Everything>("Test.Same");
    types.add<Everything>("Test.Same");
    CNA_STUDIO_EXPECT_EQ(types.problems().size(), std::size_t{1});
}

CNA_STUDIO_TEST(PrimitivesAreUnitSizedAndFaceOutwards)
{
    for (const PrimitiveShape shape : {PrimitiveShape::Box, PrimitiveShape::Sphere, PrimitiveShape::Cylinder, PrimitiveShape::Plane})
    {
        const auto& mesh = primitiveMesh(shape);
        CNA_STUDIO_EXPECT(std::fabs(mesh.boundsMax.x - 0.5f) < 1e-5f && std::fabs(mesh.boundsMin.z + 0.5f) < 1e-5f);
        const auto& part = mesh.parts.front();
        std::size_t wrong = 0;
        for (std::size_t i = 0; i + 2 < part.indices.size(); i += 3)
        {
            const auto& a = part.vertices[part.indices[i]];
            const auto& b = part.vertices[part.indices[i + 1]];
            const auto& c = part.vertices[part.indices[i + 2]];
            // Clockwise from outside: the right-handed normal points inwards.
            const Vector3 geometric = cross(b.position - a.position, c.position - a.position);
            if (dot(geometric, a.normal + b.normal + c.normal) >= 0.0f) { ++wrong; }
        }
        CNA_STUDIO_EXPECT_EQ(wrong, std::size_t{0});
    }
}

CNA_STUDIO_TEST(ASpriteAnimationHoldsItsLastFrameWithoutLoop)
{
    SpriteAnimation animation;
    animation.frames = {0, 9, 10};
    animation.framesPerSecond = 10;
    animation.loop = false;
    animation.advance(0.11f);
    CNA_STUDIO_EXPECT(animation.frameRectangle() == (Rectangle{32, 32, 32, 32}));
    animation.advance(5.0f);
    CNA_STUDIO_EXPECT(animation.position() == 2 && !animation.isPlaying());
}
