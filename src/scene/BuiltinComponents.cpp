// SPDX-License-Identifier: MS-PL
#include "CNA/Studio/Scene/BuiltinComponents.hpp"

namespace CNA::Studio
{
    namespace
    {
        PropertyDescriptor makeProperty(std::string name,
                                        std::string displayName,
                                        PropertyType type,
                                        PropertyValue defaultValue,
                                        std::string tooltip = {})
        {
            PropertyDescriptor property;
            property.name = std::move(name);
            property.displayName = std::move(displayName);
            property.type = type;
            property.defaultValue = std::move(defaultValue);
            property.tooltip = std::move(tooltip);
            return property;
        }

        ComponentDescriptor makeTransform()
        {
            ComponentDescriptor descriptor;
            descriptor.typeId = BuiltinComponentIds::kTransform;
            descriptor.displayName = "Transform";
            descriptor.category = "Core";
            descriptor.unique = true;
            // An entity without a transform has no position, so every viewport operation would
            // need a special case. Making it non-removable is cheaper than making it optional.
            descriptor.required = true;
            descriptor.properties = {
                makeProperty("position", "Position", PropertyType::Vector3, PropertyValue{StudioVector3{}},
                             "Local position relative to the parent entity."),
                makeProperty("rotation", "Rotation", PropertyType::Quaternion, PropertyValue{StudioQuaternion{}},
                             "Local rotation. The inspector presents this as Euler angles; the "
                             "stored value is always a quaternion."),
                makeProperty("scale", "Scale", PropertyType::Vector3,
                             PropertyValue{StudioVector3{1.0f, 1.0f, 1.0f}}, "Local scale."),
            };
            return descriptor;
        }

        ComponentDescriptor makeSpriteRenderer()
        {
            ComponentDescriptor descriptor;
            descriptor.typeId = BuiltinComponentIds::kSpriteRenderer;
            descriptor.displayName = "Sprite Renderer";
            descriptor.category = "Rendering";

            PropertyDescriptor layerDepth = makeProperty(
                "layerDepth", "Layer Depth", PropertyType::Float, PropertyValue{0.0f},
                "SpriteBatch layer depth: 0 is front, 1 is back, matching XNA's own convention.");
            layerDepth.minimum = 0.0;
            layerDepth.maximum = 1.0;

            PropertyDescriptor flip = makeProperty("spriteEffects", "Sprite Effects", PropertyType::Enum,
                                                   PropertyValue{PropertyValue::EnumValue{"None"}},
                                                   "Mirrors Microsoft::Xna::Framework::Graphics::SpriteEffects.");
            flip.enumOptions = {"None", "FlipHorizontally", "FlipVertically", "FlipBoth"};

            PropertyDescriptor texture = makeProperty("texture", "Texture", PropertyType::AssetReference,
                                                       PropertyValue{PropertyValue::AssetReference{}},
                                                       "Texture2D asset drawn by this sprite.");
            texture.assetType = "Texture2D";

            descriptor.properties = {
                std::move(texture),
                makeProperty("sourceRectangle", "Source Rectangle", PropertyType::Rectangle,
                             PropertyValue{StudioRectangle{}},
                             "Sub-region of the texture to draw. An empty rectangle means the whole texture."),
                makeProperty("tint", "Tint", PropertyType::Color, PropertyValue{StudioColor{}},
                             "Multiplied into the sampled texel, like SpriteBatch::Draw's color parameter."),
                makeProperty("origin", "Origin", PropertyType::Vector2, PropertyValue{StudioVector2{}},
                             "Rotation and scaling pivot, in texels."),
                std::move(layerDepth),
                std::move(flip),
            };
            return descriptor;
        }

        ComponentDescriptor makeText()
        {
            ComponentDescriptor descriptor;
            descriptor.typeId = BuiltinComponentIds::kText;
            descriptor.displayName = "Text";
            descriptor.category = "Rendering";
            PropertyDescriptor text = makeProperty("text", "Text", PropertyType::String, PropertyValue{std::string{"Text"}});
            text.multiline = true;
            PropertyDescriptor font = makeProperty("font", "Font", PropertyType::AssetReference, PropertyValue{PropertyValue::AssetReference{}},
                                                   "A TrueType or OpenType font of the project.");
            font.assetType = "Font";
            PropertyDescriptor size = makeProperty("size", "Size", PropertyType::Float, PropertyValue{24.0f}, "Of the font, in units of the scene.");
            size.minimum = 0.0;
            size.maximum = 10000.0;
            PropertyDescriptor alignment = makeProperty("alignment", "Alignment", PropertyType::Enum, PropertyValue{PropertyValue::EnumValue{"Left"}},
                                                        "What of the text is at the entity: its left edge, its middle or its right edge.");
            alignment.enumOptions = {"Left", "Center", "Right"};
            PropertyDescriptor origin = makeProperty("origin", "From Top to Bottom", PropertyType::Enum, PropertyValue{PropertyValue::EnumValue{"Top"}},
                                                     "The same, up and down.");
            origin.enumOptions = {"Top", "Middle", "Bottom"};
            PropertyDescriptor layerDepth = makeProperty("layerDepth", "Layer Depth", PropertyType::Float, PropertyValue{0.0f},
                                                         "Among the sprites: 0 in front, 1 behind.");
            layerDepth.minimum = 0.0;
            layerDepth.maximum = 1.0;
            descriptor.properties = {std::move(text), std::move(font), std::move(size), makeProperty("color", "Color", PropertyType::Color, PropertyValue{StudioColor{}}),
                                     std::move(alignment), std::move(origin), std::move(layerDepth),
                                     makeProperty("width", "Width", PropertyType::Float, PropertyValue{0.0f},
                                                  "Longer lines go on in the next one. 0 ends a line only where you do. In an interface element its box is the width."),
                                     makeProperty("shadow", "Shadow", PropertyType::Color, PropertyValue{StudioColor{0, 0, 0, 0}},
                                                  "A soft edge round the letters, so that they can be read before anything. Alpha is how strong it is.")};
            return descriptor;
        }

        ComponentDescriptor makeOnScreen()
        {
            ComponentDescriptor descriptor;
            descriptor.typeId = BuiltinComponentIds::kOnScreen;
            descriptor.displayName = "On Screen";
            descriptor.category = "Rendering";
            PropertyDescriptor anchor = makeProperty("anchor", "Anchor", PropertyType::Enum, PropertyValue{PropertyValue::EnumValue{"TopLeft"}},
                                                     "The place of the window that the position is counted from. The window is 720 units high. "
                                                     "Sprites and texts of this entity, and of those inside it, are shown there.");
            anchor.enumOptions = {"TopLeft", "Top", "TopRight", "Left", "Center", "Right", "BottomLeft", "Bottom", "BottomRight"};
            descriptor.properties = {std::move(anchor)};
            return descriptor;
        }

        /** @brief What menus are made of; see `CNA/Gameplay/Ui.hpp`. */
        std::vector<ComponentDescriptor> makeInterface()
        {
            const auto color = [](const char* name, const char* label, StudioColor value, const char* tip = "") { return makeProperty(name, label, PropertyType::Color, PropertyValue{value}, tip); };
            const auto choice = [](const char* name, const char* label, std::vector<std::string> options, const char* chosen, const char* tip = "") {
                PropertyDescriptor property = makeProperty(name, label, PropertyType::Enum, PropertyValue{PropertyValue::EnumValue{chosen}}, tip);
                property.enumOptions = std::move(options);
                return property;
            };
            const auto whole = [](const char* name, const char* label, int value, double low, double high, const char* tip = "") {
                PropertyDescriptor property = makeProperty(name, label, PropertyType::Integer, PropertyValue{value}, tip);
                property.minimum = low;
                property.maximum = high;
                return property;
            };
            const auto usable = [] { return makeProperty("interactable", "Interactable", PropertyType::Boolean, PropertyValue{true}, "Whether the player can use it now."); };
            const auto make = [](const char* id, const char* name, std::vector<PropertyDescriptor> properties) {
                ComponentDescriptor descriptor;
                descriptor.typeId = id;
                descriptor.displayName = name;
                descriptor.category = "Interface";
                descriptor.properties = std::move(properties);
                return descriptor;
            };
            const StudioColor dark{50, 60, 80, 255}, blue{120, 160, 220, 255}, green{120, 200, 130, 255};
            PropertyDescriptor texture = makeProperty("texture", "Texture", PropertyType::AssetReference, PropertyValue{PropertyValue::AssetReference{}}, "Without one it is a plain box.");
            texture.assetType = "Texture2D";
            return {
                make(BuiltinComponentIds::kUiElement, "Interface Element",
                     {makeProperty("size", "Size", PropertyType::Vector2, PropertyValue{StudioVector2{200.0f, 50.0f}}, "The window counts as 720 units high whatever its size."),
                      choice("anchor", "Anchor", {"TopLeft", "Top", "TopRight", "Left", "Center", "Right", "BottomLeft", "Bottom", "BottomRight"}, "Center",
                             "The point of its box that lies on the same point of the element around it, or of the window. Its position moves it from there."),
                      choice("stretch", "Stretch", {"None", "Width", "Height", "Both"}, "None", "As wide or as high as what it is in."),
                      makeProperty("margin", "Margin", PropertyType::Vector2, PropertyValue{StudioVector2{}}, "What is left free on either side where it stretches."),
                      makeProperty("focused", "Focused", PropertyType::Boolean, PropertyValue{false},
                                   "Has the arrow keys and the gamepad as soon as it appears. For the first button of a menu."),
                      makeProperty("overCurtain", "Over Curtain", PropertyType::Boolean, PropertyValue{false},
                                   "Drawn over the dark the picture fades to, it and what is in it: what is read while a scene is loaded.")}),
                make(BuiltinComponentIds::kUiLayout, "Interface Layout",
                     {choice("direction", "Direction", {"Column", "Row", "Grid"}, "Column", "How the elements inside follow each other. Their own positions do not count."),
                      choice("gather", "Gather", {"Begin", "Middle", "End"}, "Begin", "Where they stand when there is more room than they need."),
                      makeProperty("spacing", "Spacing", PropertyType::Float, PropertyValue{10.0f}),
                      makeProperty("padding", "Padding", PropertyType::Vector2, PropertyValue{StudioVector2{10.0f, 10.0f}}),
                      whole("columns", "Columns", 3, 1, 100, "Of a grid."),
                      makeProperty("scrolls", "Scrolls", PropertyType::Boolean, PropertyValue{false}, "Shows only what fits; the wheel and the focus move the rest. Not for a row.")}),
                make(BuiltinComponentIds::kUiImage, "Interface Image",
                     {std::move(texture), color("color", "Color", StudioColor{}, "Multiplied into the picture."),
                      whole("border", "Border", 0, 0, 1024, "So many pixels of the picture along its edges keep their size when the box is larger."),
                      makeProperty("keepShape", "Keep Shape", PropertyType::Boolean, PropertyValue{false}, "Rather smaller than the box than out of proportion.")}),
                make(BuiltinComponentIds::kUiButton, "Button",
                     {usable(), color("highlighted", "Highlighted", blue, "Takes the place of the image's colour."), color("pressed", "Pressed", {70, 110, 170, 255}),
                      color("disabled", "Disabled", {90, 90, 90, 160}),
                      makeProperty("opens", "Opens Scene", PropertyType::String, PropertyValue{std::string{}}, "Such as Scenes/Level1.cnascene. Needs no code.")}),
                make(BuiltinComponentIds::kUiToggle, "Toggle",
                     {makeProperty("on", "On", PropertyType::Boolean, PropertyValue{false}), usable(), color("box", "Box", dark), color("mark", "Mark", green)}),
                make(BuiltinComponentIds::kUiSlider, "Slider",
                     {makeProperty("value", "Value", PropertyType::Float, PropertyValue{0.5f}), makeProperty("minimum", "Minimum", PropertyType::Float, PropertyValue{0.0f}),
                      makeProperty("maximum", "Maximum", PropertyType::Float, PropertyValue{1.0f}), makeProperty("step", "Step", PropertyType::Float, PropertyValue{0.0f}, "0 allows any value."),
                      usable(), color("track", "Track", dark), color("fill", "Fill", blue), color("handle", "Handle", StudioColor{})}),
                make(BuiltinComponentIds::kUiProgress, "Progress Bar",
                     {makeProperty("value", "Value", PropertyType::Float, PropertyValue{1.0f}), makeProperty("maximum", "Maximum", PropertyType::Float, PropertyValue{1.0f}),
                      color("background", "Background", dark), color("fill", "Fill", green)}),
                make(BuiltinComponentIds::kUiTextInput, "Text Input",
                     {makeProperty("value", "Value", PropertyType::String, PropertyValue{std::string{}}, "What the player wrote. The words of the Text beside it are the hint while this is empty."),
                      whole("maximumLength", "Maximum Length", 32, 1, 100000, "In characters."), usable()}),
            };
        }

        ComponentDescriptor makeCamera()
        {
            ComponentDescriptor descriptor;
            descriptor.typeId = BuiltinComponentIds::kCamera;
            descriptor.displayName = "Camera";
            descriptor.category = "Rendering";

            PropertyDescriptor projection = makeProperty("projection", "Projection", PropertyType::Enum,
                                                         PropertyValue{PropertyValue::EnumValue{"Orthographic"}},
                                                         "Orthographic is the 2D default; Perspective becomes "
                                                         "meaningful in plan.md Phase 3.");
            projection.enumOptions = {"Orthographic", "Perspective"};

            PropertyDescriptor fieldOfView = makeProperty("fieldOfView", "Field Of View", PropertyType::Float,
                                                          PropertyValue{45.0f},
                                                          "Vertical field of view in degrees. Perspective only.");
            fieldOfView.minimum = 1.0;
            fieldOfView.maximum = 179.0;

            descriptor.properties = {
                std::move(projection),
                makeProperty("orthographicSize", "Orthographic Size", PropertyType::Float, PropertyValue{600.0f},
                             "Visible height in world units. Orthographic only."),
                std::move(fieldOfView),
                makeProperty("nearPlane", "Near Plane", PropertyType::Float, PropertyValue{0.1f}),
                makeProperty("farPlane", "Far Plane", PropertyType::Float, PropertyValue{1000.0f}),
                makeProperty("clearColor", "Clear Color", PropertyType::Color,
                             PropertyValue{StudioColor{100, 149, 237, 255}},
                             "Defaults to XNA's CornflowerBlue, because of course it does."),
                makeProperty("isPrimary", "Primary", PropertyType::Boolean, PropertyValue{true},
                             "The camera the game starts with. Exactly one should be primary."),
            };
            return descriptor;
        }

        ComponentDescriptor makeAudioSource()
        {
            ComponentDescriptor descriptor;
            descriptor.typeId = BuiltinComponentIds::kAudioSource;
            descriptor.displayName = "Audio Source";
            descriptor.category = "Audio";

            PropertyDescriptor volume = makeProperty("volume", "Volume", PropertyType::Float, PropertyValue{1.0f});
            volume.minimum = 0.0;
            volume.maximum = 1.0;

            PropertyDescriptor pan = makeProperty("pan", "Pan", PropertyType::Float, PropertyValue{0.0f},
                                                  "-1 is fully left, +1 fully right.");
            pan.minimum = -1.0;
            pan.maximum = 1.0;

            PropertyDescriptor pitch = makeProperty("pitch", "Pitch", PropertyType::Float, PropertyValue{0.0f},
                                                    "XNA's pitch range, in octaves.");
            pitch.minimum = -1.0;
            pitch.maximum = 1.0;

            PropertyDescriptor clip = makeProperty("clip", "Clip", PropertyType::AssetReference,
                                                    PropertyValue{PropertyValue::AssetReference{}},
                                                    "SoundEffect asset to play.");
            clip.assetType = "SoundEffect";

            descriptor.properties = {
                std::move(clip),
                makeProperty("playOnAwake", "Play On Awake", PropertyType::Boolean, PropertyValue{false}),
                makeProperty("loop", "Loop", PropertyType::Boolean, PropertyValue{false}),
                std::move(volume),
                std::move(pan),
                std::move(pitch),
                makeProperty("is3D", "3D Positioned", PropertyType::Boolean, PropertyValue{false},
                             "When set, the source is positioned by its Transform via AudioEmitter."),
                makeProperty("group", "Group", PropertyType::String, PropertyValue{std::string{"Sounds"}},
                             "Which of the player's volumes counts, such as Music. A game sets them in its settings."),
            };
            descriptor.unique = false;
            return descriptor;
        }

        ComponentDescriptor makeModelRenderer()
        {
            ComponentDescriptor descriptor;
            descriptor.typeId = BuiltinComponentIds::kModelRenderer;
            descriptor.displayName = "Model Renderer";
            descriptor.category = "Rendering (3D)";
            PropertyDescriptor model = makeProperty("model", "Model", PropertyType::AssetReference,
                                                     PropertyValue{PropertyValue::AssetReference{}},
                                                     "Model asset to draw.");
            model.assetType = "Model";

            PropertyDescriptor material =
                makeProperty("material", "Material Override", PropertyType::AssetReference,
                             PropertyValue{PropertyValue::AssetReference{}},
                             "Replaces the material of every part. For one part at a time, use the "
                             "Part Materials list below.");
            material.assetType = "Material";

            // ED-410. Keyed by the part's *name* rather than by its index, which is the decision
            // worth recording because indices are the obvious choice and are wrong here. A model
            // reimported with a mesh added in the middle shifts every index after it, and an
            // index-keyed override then points at a different part while still looking perfectly
            // valid -- there is nothing for validation to notice. A name that no longer matches
            // anything is detectable, and a wrong answer that can be reported beats a wrong answer
            // that cannot.
            PropertyDescriptor part = makeProperty("part", "Part", PropertyType::String,
                                                   PropertyValue{std::string{}},
                                                   "The mesh part's name, as the importer read it.");
            PropertyDescriptor partMaterial =
                makeProperty("material", "Material", PropertyType::AssetReference,
                             PropertyValue{PropertyValue::AssetReference{}});
            partMaterial.assetType = "Material";

            PropertyDescriptor materials =
                makeProperty("materials", "Part Materials", PropertyType::List,
                             PropertyValue{PropertyValue::ListValue{}},
                             "A material per named mesh part. Overrides the single Material "
                             "Override for the parts it names, and leaves the rest alone.");
            materials.elementType = PropertyType::Structure;
            materials.structureFields = {std::move(part), std::move(partMaterial)};

            PropertyDescriptor farModel = makeProperty("farModel", "Far Model", PropertyType::AssetReference, PropertyValue{PropertyValue::AssetReference{}},
                                                       "A simpler model that is drawn in its place when it is far.");
            farModel.assetType = "Model";
            PropertyDescriptor shadowModel = makeProperty("shadowModel", "Shadow Model", PropertyType::AssetReference, PropertyValue{PropertyValue::AssetReference{}},
                                                          "What casts the shadow in its place and is not seen itself: solid leaves for a tree whose leaves are pictures, or something simpler.");
            shadowModel.assetType = "Model";

            descriptor.properties = {
                std::move(model),
                std::move(material),
                std::move(materials),
                makeProperty("castShadows", "Cast Shadows", PropertyType::Boolean, PropertyValue{true}),
                makeProperty("receiveShadows", "Receive Shadows", PropertyType::Boolean, PropertyValue{true}),
                makeProperty("getsWet", "Gets Wet", PropertyType::Boolean, PropertyValue{true}, "Off for what has a roof over it: the wetness of the scene then leaves it dry."),
                makeProperty("waves", "Waves", PropertyType::Float, PropertyValue{0.0}, "Above 0 the model is water, and mirrors what stands round it. 1: the waves of a river on a fair day."),
                makeProperty("drawDistance", "Draw Distance", PropertyType::Float, PropertyValue{0.0},
                             "Farther from the camera than this it is not drawn. 0 draws it always."),
                std::move(farModel),
                makeProperty("farDistance", "Far From", PropertyType::Float, PropertyValue{60.0}, "How far from the camera the Far Model takes its place."),
                std::move(shadowModel),
            };
            return descriptor;
        }

        ComponentDescriptor makeMeshRenderer()
        {
            ComponentDescriptor descriptor;
            descriptor.typeId = BuiltinComponentIds::kMeshRenderer;
            descriptor.displayName = "Mesh Renderer";
            descriptor.category = "Rendering (3D)";
            PropertyDescriptor shape = makeProperty("shape", "Shape", PropertyType::Enum,
                                                    PropertyValue{PropertyValue::EnumValue{"Box"}},
                                                    "A solid of size 1. The Transform's scale makes it larger.");
            shape.enumOptions = {"Box", "Sphere", "Cylinder", "Plane"};
            PropertyDescriptor material =
                makeProperty("material", "Material", PropertyType::AssetReference,
                             PropertyValue{PropertyValue::AssetReference{}}, "Optional. Plain white without one.");
            material.assetType = "Material";
            descriptor.properties = {
                std::move(shape),
                makeProperty("color", "Color", PropertyType::Color, PropertyValue{StudioColor{}},
                             "Multiplies the material's colour."),
                std::move(material),
                makeProperty("castShadows", "Cast Shadows", PropertyType::Boolean, PropertyValue{true}),
            };
            return descriptor;
        }

        ComponentDescriptor makeModelAnimation()
        {
            ComponentDescriptor descriptor;
            descriptor.typeId = BuiltinComponentIds::kModelAnimation;
            descriptor.displayName = "Model Animation";
            descriptor.category = "Rendering (3D)";
            PropertyDescriptor movesFrom = makeProperty("movesFrom", "Animations From", PropertyType::AssetReference, PropertyValue{PropertyValue::AssetReference{}},
                                                        "Another model whose animations this one plays: joints of the same names move alike.");
            movesFrom.assetType = "Model";
            descriptor.properties = {
                makeProperty("clip", "Animation", PropertyType::String, PropertyValue{std::string{}}, "By its name in the model's file. The first one when this is empty."),
                movesFrom,
                makeProperty("speed", "Speed", PropertyType::Float, PropertyValue{1.0f}, "2 is twice as fast, -1 backwards."),
                makeProperty("loop", "Loop", PropertyType::Boolean, PropertyValue{true}),
                makeProperty("playing", "Playing", PropertyType::Boolean, PropertyValue{true}),
                makeProperty("blend", "Blend Time", PropertyType::Float, PropertyValue{0.2f}, "Seconds to go over from one animation to the next."),
            };
            return descriptor;
        }

        ComponentDescriptor makeFollowJoint()
        {
            ComponentDescriptor descriptor;
            descriptor.typeId = BuiltinComponentIds::kFollowJoint;
            descriptor.displayName = "Follow Joint";
            descriptor.category = "Rendering (3D)";
            descriptor.properties = {makeProperty("joint", "Joint", PropertyType::String, PropertyValue{std::string{}},
                                                  "The joint of the parent's animated model that this entity is held by.")};
            return descriptor;
        }

        ComponentDescriptor makeSceneInclude()
        {
            ComponentDescriptor descriptor;
            descriptor.typeId = BuiltinComponentIds::kSceneInclude;
            descriptor.displayName = "Scene Include";
            descriptor.category = "Core";
            descriptor.properties = {makeProperty("scene", "Scene", PropertyType::String, PropertyValue{std::string{}},
                                                  "A scene of the project that is part of this one, such as \"Scenes/City.cnascene\".")};
            return descriptor;
        }

        ComponentDescriptor makeSequence()
        {
            ComponentDescriptor descriptor;
            descriptor.typeId = BuiltinComponentIds::kSequence;
            descriptor.displayName = "Sequence";
            descriptor.category = "Core";
            descriptor.properties = {
                makeProperty("script", "Script", PropertyType::String, PropertyValue{std::string{}},
                             "A line for each thing that happens: wait 2, move Gate to GateOpen in 2, say \"Guard\" \"It is open.\""),
                makeProperty("autoStart", "Start with the Scene", PropertyType::Boolean, PropertyValue{true}),
            };
            return descriptor;
        }

        ComponentDescriptor makeTrigger()
        {
            ComponentDescriptor descriptor;
            descriptor.typeId = BuiltinComponentIds::kTrigger;
            descriptor.displayName = "Trigger";
            descriptor.category = "Core";
            descriptor.properties = {
                makeProperty("signal", "Signal", PropertyType::String, PropertyValue{std::string{}}, "What a Sequence's \"wait for\" waits for."),
                makeProperty("tag", "Tag", PropertyType::String, PropertyValue{std::string{}}, "Only what has this tag counts. Empty: everything."),
                makeProperty("once", "Once", PropertyType::Boolean, PropertyValue{false}, "It stays said when they have left."),
            };
            return descriptor;
        }

        ComponentDescriptor makeParticleEmitter()
        {
            ComponentDescriptor descriptor;
            descriptor.typeId = BuiltinComponentIds::kParticleEmitter;
            descriptor.displayName = "Particle Emitter";
            descriptor.category = "Rendering";
            const auto add = [&](PropertyDescriptor property, double minimum = 0.0, double maximum = 0.0) {
                property.minimum = minimum;
                property.maximum = maximum;
                descriptor.properties.push_back(std::move(property));
            };
            const auto number = [](const char* name, const char* label, float value, const char* tooltip = "") {
                return makeProperty(name, label, PropertyType::Float, PropertyValue{value}, tooltip);
            };
            const auto whole = [](const char* name, const char* label, std::int64_t value, const char* tooltip) {
                return makeProperty(name, label, PropertyType::Integer, PropertyValue{value}, tooltip);
            };
            const auto flag = [](const char* name, const char* label, const char* tooltip) {
                return makeProperty(name, label, PropertyType::Boolean, PropertyValue{false}, tooltip);
            };
            PropertyDescriptor texture = makeProperty("texture", "Texture", PropertyType::AssetReference, PropertyValue{PropertyValue::AssetReference{}},
                                                      "What each particle looks like. A soft dot without one.");
            texture.assetType = "Texture2D";
            add(std::move(texture));
            add(number("rate", "Rate", 30.0f, "How many begin each second."));
            add(whole("burst", "Burst", 0, "How many begin at once, at the start."));
            add(number("duration", "Duration", 0.0f, "Seconds until it stops. 0 goes on for ever."));
            add(flag("removeWhenDone", "Remove When Done", "Destroys the entity when it has stopped and the last particle is gone."));
            add(whole("maximum", "Maximum", 1000, "Never more than this at a time."), 0.0, 100000.0);
            add(number("lifetime", "Lifetime", 1.5f, "Seconds each of them lasts."));
            add(number("speed", "Speed", 2.0f, "Units per second, to where the entity's own up is."));
            add(number("angle", "Angle", 20.0f, "Degrees they may stray from that. 180 is everywhere."), 0.0, 180.0);
            add(makeProperty("area", "Area", PropertyType::Vector3, PropertyValue{StudioVector3{}}, "How large the box is that they begin in."));
            add(number("variation", "Variation", 0.4f, "How much lifetime, speed and size differ from one to the next."), 0.0, 1.0);
            add(number("gravityScale", "Gravity Scale", 0.0f, "0 floats, 1 falls as a body does, -0.1 rises as smoke."));
            add(number("drag", "Drag", 0.0f, "How much the air slows them."));
            add(number("startSize", "Start Size", 0.2f));
            add(number("endSize", "End Size", 0.05f));
            add(makeProperty("startColor", "Start Color", PropertyType::Color, PropertyValue{StudioColor{255, 255, 255, 255}}));
            add(makeProperty("endColor", "End Color", PropertyType::Color, PropertyValue{StudioColor{255, 255, 255, 0}}));
            add(number("spin", "Spin", 0.0f, "Degrees per second they turn at most, either way."));
            add(flag("additive", "Additive", "Adds its light to what is behind, as fire and sparks do."));
            add(flag("followEntity", "Follow Entity", "They move along with the entity, instead of staying behind it."));
            add(number("layerDepth", "Layer Depth", 0.0f, "Among sprites: larger is further back."), 0.0, 1.0);
            return descriptor;
        }

        /** @brief @p shape and what all colliders have. */
        std::vector<PropertyDescriptor> colliderProperties(std::vector<PropertyDescriptor> shape)
        {
            shape.push_back(makeProperty("center", "Center", PropertyType::Vector3, PropertyValue{StudioVector3{}},
                                         "Offset from the entity's position."));
            shape.push_back(makeProperty("trigger", "Trigger", PropertyType::Boolean, PropertyValue{false},
                                         "Only reports what touches it and stops nothing."));
            PropertyDescriptor friction = makeProperty("friction", "Friction", PropertyType::Float, PropertyValue{0.5f}, "0 slides as on ice.");
            shape.push_back(std::move(friction));
            PropertyDescriptor bounciness = makeProperty("bounciness", "Bounciness", PropertyType::Float, PropertyValue{0.0f}, "1 bounces back as fast as it came.");
            bounciness.minimum = 0.0;
            bounciness.maximum = 1.0;
            shape.push_back(std::move(bounciness));
            return shape;
        }

        ComponentDescriptor makeBoxCollider()
        {
            ComponentDescriptor descriptor;
            descriptor.typeId = BuiltinComponentIds::kBoxCollider;
            descriptor.displayName = "Box Collider";
            descriptor.category = "Physics";
            descriptor.properties = colliderProperties({
                makeProperty("size", "Size", PropertyType::Vector3,
                             PropertyValue{StudioVector3{1.0f, 1.0f, 1.0f}}, "Before the Transform's scale."),
            });
            return descriptor;
        }

        ComponentDescriptor makeSphereCollider()
        {
            ComponentDescriptor descriptor;
            descriptor.typeId = BuiltinComponentIds::kSphereCollider;
            descriptor.displayName = "Sphere Collider";
            descriptor.category = "Physics";
            PropertyDescriptor radius = makeProperty("radius", "Radius", PropertyType::Float, PropertyValue{0.5f}, "Before the Transform's scale.");
            descriptor.properties = colliderProperties({std::move(radius)});
            return descriptor;
        }

        ComponentDescriptor makeCapsuleCollider()
        {
            ComponentDescriptor descriptor;
            descriptor.typeId = BuiltinComponentIds::kCapsuleCollider;
            descriptor.displayName = "Capsule Collider";
            descriptor.category = "Physics";
            PropertyDescriptor radius = makeProperty("radius", "Radius", PropertyType::Float, PropertyValue{0.5f}, "Before the Transform's scale.");
            PropertyDescriptor height = makeProperty("height", "Height", PropertyType::Float, PropertyValue{2.0f}, "Along Y, with both round ends.");
            descriptor.properties = colliderProperties({std::move(radius), std::move(height)});
            return descriptor;
        }

        ComponentDescriptor makeTilemapCollider()
        {
            ComponentDescriptor descriptor;
            descriptor.typeId = BuiltinComponentIds::kTilemapCollider;
            descriptor.displayName = "Tilemap Collider";
            descriptor.category = "Physics";
            PropertyDescriptor solid = makeProperty("solid", "Solid Tiles", PropertyType::List, PropertyValue{PropertyValue::ListValue{}},
                                                    "The numbers of the tiles that stop things, counted along the sheet from 0. All when there are none here.");
            solid.elementType = PropertyType::Integer;
            descriptor.properties = colliderProperties({std::move(solid)});
            return descriptor;
        }

        ComponentDescriptor makeModelCollider()
        {
            ComponentDescriptor descriptor;
            descriptor.typeId = BuiltinComponentIds::kModelCollider;
            descriptor.displayName = "Model Collider";
            descriptor.category = "Physics";
            PropertyDescriptor model = makeProperty("model", "Model", PropertyType::AssetReference, PropertyValue{PropertyValue::AssetReference{}},
                                                    "One of simpler shapes, in place of the one that is seen. Without a Model Renderer it is all there is.");
            model.assetType = "Model";
            descriptor.properties = colliderProperties({
                makeProperty("convex", "Convex", PropertyType::Boolean, PropertyValue{false},
                             "A hull round the model that leaves out its hollows. What has a Rigid Body, a trigger, and everything in a 2D scene gets one anyway."),
                std::move(model),
            });
            return descriptor;
        }

        ComponentDescriptor makeOccluder()
        {
            ComponentDescriptor descriptor;
            descriptor.typeId = BuiltinComponentIds::kOccluder;
            descriptor.displayName = "Occluder";
            descriptor.category = "Rendering (3D)";
            PropertyDescriptor model = makeProperty("model", "Model", PropertyType::AssetReference, PropertyValue{PropertyValue::AssetReference{}},
                                                    "A shape of few triangles that lies within the walls one sees. What is wholly behind it is not drawn, and costs nothing.");
            model.assetType = "Model";
            descriptor.properties = {std::move(model)};
            return descriptor;
        }

        ComponentDescriptor makeRigidBody()
        {
            ComponentDescriptor descriptor;
            descriptor.typeId = BuiltinComponentIds::kRigidBody;
            descriptor.displayName = "Rigid Body";
            descriptor.category = "Physics";
            PropertyDescriptor mass = makeProperty("mass", "Mass", PropertyType::Float, PropertyValue{1.0f}, "In kilograms, whatever its size.");
            PropertyDescriptor drag = makeProperty("drag", "Drag", PropertyType::Float, PropertyValue{0.0f}, "How much the air slows it.");
            PropertyDescriptor angularDrag = makeProperty("angularDrag", "Angular Drag", PropertyType::Float, PropertyValue{0.05f}, "How much the air slows its turning.");
            descriptor.properties = {
                std::move(mass),
                makeProperty("gravityScale", "Gravity Scale", PropertyType::Float, PropertyValue{1.0f}, "0 floats, -1 falls upwards."),
                std::move(drag),
                std::move(angularDrag),
                makeProperty("velocity", "Velocity", PropertyType::Vector3, PropertyValue{StudioVector3{}}, "Units per second. Here, what it begins with."),
                makeProperty("angularVelocity", "Angular Velocity", PropertyType::Vector3, PropertyValue{StudioVector3{}}, "Radians per second about each axis."),
                makeProperty("freezeRotation", "Freeze Rotation", PropertyType::Boolean, PropertyValue{false}, "It moves but never turns, as a walking figure."),
                makeProperty("continuous", "Continuous", PropertyType::Boolean, PropertyValue{false}, "For small, fast things that would pass through walls."),
                makeProperty("smooth", "Smooth", PropertyType::Boolean, PropertyValue{false}, "Moves it between two fixed steps too, for screens that do not show 60 pictures a second. It is then up to one step late."),
            };
            return descriptor;
        }

        ComponentDescriptor makeCharacter()
        {
            ComponentDescriptor descriptor;
            descriptor.typeId = BuiltinComponentIds::kCharacter;
            descriptor.displayName = "Character";
            descriptor.category = "Physics";
            PropertyDescriptor steepest = makeProperty("steepest", "Steepest", PropertyType::Float, PropertyValue{50.0f}, "Degrees of a slope it can still walk on. It slides down what is steeper.");
            steepest.minimum = 0.0;
            steepest.maximum = 89.0;
            descriptor.properties = {
                std::move(steepest),
                makeProperty("stepHeight", "Step Height", PropertyType::Float, PropertyValue{0.4f}, "How high a stair it walks up, and down without leaving the ground."),
                makeProperty("gravityScale", "Gravity Scale", PropertyType::Float, PropertyValue{1.0f}, "0 floats, -1 falls upwards."),
                makeProperty("mass", "Mass", PropertyType::Float, PropertyValue{70.0f}, "In kilograms: how heavily it stands on what can move."),
                makeProperty("strength", "Strength", PropertyType::Float, PropertyValue{0.5f}, "How hard it pushes bodies out of its way, measured by its own weight. 0 pushes nothing."),
                makeProperty("smooth", "Smooth", PropertyType::Boolean, PropertyValue{false}, "Moves it between two fixed steps too, for screens that do not show 60 pictures a second. It is then up to one step late."),
            };
            return descriptor;
        }

        ComponentDescriptor makeJoint()
        {
            ComponentDescriptor descriptor;
            descriptor.typeId = BuiltinComponentIds::kJoint;
            descriptor.displayName = "Joint";
            descriptor.category = "Physics";
            PropertyDescriptor kind = makeProperty("kind", "Kind", PropertyType::Enum, PropertyValue{PropertyValue::EnumValue{"Hinge"}},
                                                   "What it lets the entity do: turn about the axis, turn any way, nothing, move along the axis, or keep its distance.");
            kind.enumOptions = {"Hinge", "Ball", "Fixed", "Slider", "Distance"};
            PropertyDescriptor damping = makeProperty("damping", "Damping", PropertyType::Float, PropertyValue{0.5f}, "How soon the spring comes to rest: 0 never, 1 without swinging.");
            damping.minimum = 0.0;
            damping.maximum = 1.0;
            descriptor.properties = {
                std::move(kind),
                makeProperty("other", "Joined To", PropertyType::EntityReference, PropertyValue{PropertyValue::EntityReference{}}, "What it is joined to, which needs a collider or a Rigid Body. Nothing: the place where it is when the game begins."),
                makeProperty("anchor", "Anchor", PropertyType::Vector3, PropertyValue{StudioVector3{}}, "Where on this entity, from its position."),
                makeProperty("otherAnchor", "Other Anchor", PropertyType::Vector3, PropertyValue{StudioVector3{}}, "Of a Distance: where on the other, from its position."),
                makeProperty("axis", "Axis", PropertyType::Vector3, PropertyValue{StudioVector3{0.0f, 1.0f, 0.0f}}, "What a Hinge turns about and a Slider moves along, as the entity is turned. A Hinge in a 2D scene turns in the picture."),
                makeProperty("limited", "Limited", PropertyType::Boolean, PropertyValue{false}, "Not further than from Lowest to Highest. A Distance without limits stays as long as it is."),
                makeProperty("lowest", "Lowest", PropertyType::Float, PropertyValue{0.0f}, "Degrees of a Hinge and units of a Slider from where it begins, or the shortest Distance."),
                makeProperty("highest", "Highest", PropertyType::Float, PropertyValue{90.0f}, "Degrees of a Hinge and units of a Slider from where it begins, or the longest Distance."),
                makeProperty("motorSpeed", "Motor Speed", PropertyType::Float, PropertyValue{0.0f}, "Degrees or units per second that a Hinge or a Slider is driven at."),
                makeProperty("motorForce", "Motor Force", PropertyType::Float, PropertyValue{0.0f}, "How strongly at most. 0 is no motor; with a speed of 0 it brakes."),
                makeProperty("spring", "Spring", PropertyType::Float, PropertyValue{0.0f}, "How often a second it swings back from its limits or its length. 0 is hard."),
                std::move(damping),
                makeProperty("breakForce", "Break Force", PropertyType::Float, PropertyValue{0.0f}, "It breaks when it has to hold more than this. 0 never does."),
                makeProperty("collide", "Collide", PropertyType::Boolean, PropertyValue{false}, "Whether the two still touch each other."),
            };
            return descriptor;
        }

        ComponentDescriptor makeVehicle()
        {
            ComponentDescriptor descriptor;
            descriptor.typeId = BuiltinComponentIds::kVehicle;
            descriptor.displayName = "Vehicle";
            descriptor.category = "Physics";
            PropertyDescriptor lean = makeProperty("steepestLean", "Steepest Lean", PropertyType::Float, PropertyValue{180.0f}, "Degrees it can lean at most. 180 lets it roll over.");
            lean.minimum = 0.0;
            lean.maximum = 180.0;
            descriptor.properties = {
                makeProperty("topSpeed", "Top Speed", PropertyType::Float, PropertyValue{30.0f}, "Units per second on level ground. Backwards it reaches a quarter of it."),
                makeProperty("acceleration", "Acceleration", PropertyType::Float, PropertyValue{8.0f}, "How much faster it gets in a second at the start, whatever its mass. Tyres that slip give less."),
                makeProperty("braking", "Braking", PropertyType::Float, PropertyValue{10.0f}, "How much slower the brakes make it in a second. Tyres that slip give less."),
                makeProperty("centerOfMass", "Center Of Mass", PropertyType::Vector3, PropertyValue{StudioVector3{}}, "Where its weight is, from the middle of its colliders. The lower, the harder it is to tip over."),
                std::move(lean),
            };
            return descriptor;
        }

        ComponentDescriptor makeWheel()
        {
            ComponentDescriptor descriptor;
            descriptor.typeId = BuiltinComponentIds::kWheel;
            descriptor.displayName = "Wheel";
            descriptor.category = "Physics";
            PropertyDescriptor steer = makeProperty("steer", "Steer", PropertyType::Float, PropertyValue{0.0f}, "Degrees it turns to a side at most. 0 does not steer, and less than 0 steers the other way.");
            steer.minimum = -80.0;
            steer.maximum = 80.0;
            PropertyDescriptor damping = makeProperty("damping", "Damping", PropertyType::Float, PropertyValue{0.5f}, "How soon the spring comes to rest: 0 never, 1 without swinging.");
            damping.minimum = 0.0;
            damping.maximum = 1.0;
            descriptor.properties = {
                makeProperty("radius", "Radius", PropertyType::Float, PropertyValue{0.35f}, "Before the Transform's scale."),
                makeProperty("width", "Width", PropertyType::Float, PropertyValue{0.2f}, "Before the Transform's scale."),
                std::move(steer),
                makeProperty("driven", "Driven", PropertyType::Boolean, PropertyValue{true}, "Whether the engine turns it."),
                makeProperty("handBrake", "Hand Brake", PropertyType::Boolean, PropertyValue{false}, "Whether the hand brake locks it."),
                makeProperty("grip", "Grip", PropertyType::Float, PropertyValue{1.0f}, "How well the tyre holds. The friction of the ground's collider counts as well."),
                makeProperty("travel", "Travel", PropertyType::Float, PropertyValue{0.15f}, "How far it can move up and down from where it stands."),
                makeProperty("spring", "Spring", PropertyType::Float, PropertyValue{1.8f}, "How often a second the vehicle would swing on it: 1 is soft, 3 is hard."),
                std::move(damping),
            };
            return descriptor;
        }

        ComponentDescriptor makeLight()
        {
            ComponentDescriptor descriptor;
            descriptor.typeId = BuiltinComponentIds::kLight;
            descriptor.displayName = "Light";
            descriptor.category = "Rendering (3D)";

            PropertyDescriptor kind = makeProperty("kind", "Type", PropertyType::Enum,
                                                   PropertyValue{PropertyValue::EnumValue{"Directional"}});
            kind.enumOptions = {"Directional", "Point", "Spot"};

            // A directional light has no position, so it has nothing for a range to fall off
            // from -- and the field was editable on all three kinds with a tooltip that said so
            // and nothing that acted on it (`plan.md` STUDIO-20001). Greyed rather than hidden,
            // which is the rule this shell already follows for the 3D-only commands and for the
            // gizmo space toggle under Scale (`STUDIO-12004`): somebody who goes looking for a
            // field should find it and see why it is dead.
            PropertyDescriptor range =
                makeProperty("range", "Range", PropertyType::Float, PropertyValue{10.0f},
                             "How far the light reaches. Point and Spot only.");
            range.appliesWhen = PropertyAppliesWhen{"kind", {"Point", "Spot"}};

            // A spot light's cone (`plan.md` STUDIO-20003). Authored in degrees, because that is
            // what a person types, and carried to the renderer in radians. Half-angles, matching
            // what CNA's punctual-light extension takes: the outer one is where the cone ends and
            // the inner one where it stops being fully lit.
            PropertyDescriptor inner =
                makeProperty("innerAngle", "Inner Angle", PropertyType::Float,
                             PropertyValue{25.0f},
                             "Half-angle of the fully lit centre, in degrees. Spot only.");
            inner.minimum = 0.0;
            inner.maximum = 89.0;
            inner.appliesWhen = PropertyAppliesWhen{"kind", {"Spot"}};

            PropertyDescriptor outer =
                makeProperty("outerAngle", "Outer Angle", PropertyType::Float,
                             PropertyValue{35.0f},
                             "Half-angle at which the cone ends, in degrees. Spot only.");
            outer.minimum = 0.0;
            outer.maximum = 89.0;
            outer.appliesWhen = PropertyAppliesWhen{"kind", {"Spot"}};

            descriptor.properties = {
                std::move(kind),
                makeProperty("color", "Color", PropertyType::Color, PropertyValue{StudioColor{}}),
                makeProperty("intensity", "Intensity", PropertyType::Float, PropertyValue{1.0f},
                             "Multiplies the colour. Over one is over-bright, which is allowed."),
                std::move(range),
                std::move(inner),
                std::move(outer),
                makeProperty("drawDistance", "Draw Distance", PropertyType::Float, PropertyValue{0.0f},
                             "Farther from the camera than this it gives no light. 0: always."),
            };
            return descriptor;
        }

        ComponentDescriptor makeTags()
        {
            ComponentDescriptor descriptor;
            descriptor.typeId = BuiltinComponentIds::kTags;
            descriptor.displayName = "Tags";
            descriptor.category = "Core";

            // Its own component rather than a field on StudioEntity. A tag is a *game* concept,
            // and the entity type is deliberately not one (D-04); an entity that never needed a
            // tag should not carry an empty list of them into every scene file.
            PropertyDescriptor tags = makeProperty(
                "tags", "Tags", PropertyType::List, PropertyValue{PropertyValue::ListValue{}},
                "Free-form labels the game can query. Order is not meaningful.");
            tags.elementType = PropertyType::String;

            descriptor.properties = {std::move(tags)};
            return descriptor;
        }

        ComponentDescriptor makeAudioListener()
        {
            ComponentDescriptor descriptor;
            descriptor.typeId = BuiltinComponentIds::kAudioListener;
            descriptor.displayName = "Audio Listener";
            descriptor.category = "Audio";

            // Position and orientation come from the entity's Transform rather than being repeated
            // here: two places to say where the listener is would be two places to disagree, and
            // the one the scene draws is the transform. Only velocity is its own field, because
            // nothing else in the editor carries it.
            descriptor.properties = {
                makeProperty("velocity", "Velocity", PropertyType::Vector3, PropertyValue{StudioVector3{}},
                             "For Doppler. The listener's position and orientation come from the "
                             "entity's Transform."),
                makeProperty("dopplerScale", "Doppler Scale", PropertyType::Float, PropertyValue{1.0f},
                             "Multiplies the pitch shift. Zero turns Doppler off entirely."),
            };
            return descriptor;
        }

        ComponentDescriptor makeTilemap()
        {
            ComponentDescriptor descriptor;
            descriptor.typeId = BuiltinComponentIds::kTilemap;
            descriptor.displayName = "Tilemap";
            descriptor.category = "Rendering";

            PropertyDescriptor tileSet = makeProperty("tileSet", "Tile Set", PropertyType::AssetReference,
                                                       PropertyValue{PropertyValue::AssetReference{}},
                                                       "Texture2D holding the tiles, in a grid.");
            tileSet.assetType = "Texture2D";

            PropertyDescriptor columns = makeProperty("columns", "Columns", PropertyType::Integer,
                                                      PropertyValue{std::int64_t{16}},
                                                      "Map width, in tiles.");
            columns.minimum = 0.0;
            columns.maximum = 4096.0;

            PropertyDescriptor rows = makeProperty("rows", "Rows", PropertyType::Integer,
                                                   PropertyValue{std::int64_t{16}}, "Map height, in tiles.");
            rows.minimum = 0.0;
            rows.maximum = 4096.0;

            PropertyDescriptor sheetColumns =
                makeProperty("sheetColumns", "Sheet Columns", PropertyType::Integer,
                             PropertyValue{std::int64_t{8}},
                             "How many tiles across the tile set is. Together with the tile size "
                             "this turns a tile index into a source rectangle.");
            sheetColumns.minimum = 1.0;
            sheetColumns.maximum = 4096.0;

            // A flat list of indices, in an ordinary List property. No new serialised structure and
            // no new property type, so a scene holding a tilemap is readable by anything that could
            // already read a scene.
            PropertyDescriptor tiles = makeProperty(
                "tiles", "Tiles", PropertyType::List, PropertyValue{PropertyValue::ListValue{}},
                "Row-major tile indices; -1 is empty. Painted in the viewport rather than typed.");
            tiles.elementType = PropertyType::Integer;
            tiles.readOnly = true;

            descriptor.properties = {
                std::move(tileSet),
                makeProperty("tileWidth", "Tile Width", PropertyType::Integer, PropertyValue{std::int64_t{32}},
                             "Tile size in pixels, in the sheet and on screen."),
                makeProperty("tileHeight", "Tile Height", PropertyType::Integer, PropertyValue{std::int64_t{32}}),
                std::move(sheetColumns),
                std::move(columns),
                std::move(rows),
                std::move(tiles),
            };
            return descriptor;
        }

        ComponentDescriptor makeSpriteAnimation()
        {
            ComponentDescriptor descriptor;
            descriptor.typeId = BuiltinComponentIds::kSpriteAnimation;
            descriptor.displayName = "Sprite Animation";
            descriptor.category = "Rendering";

            PropertyDescriptor sheet = makeProperty("sheet", "Sheet", PropertyType::AssetReference,
                                                     PropertyValue{PropertyValue::AssetReference{}},
                                                     "Texture2D holding the frames, in a grid.");
            sheet.assetType = "Texture2D";

            PropertyDescriptor sheetColumns =
                makeProperty("sheetColumns", "Sheet Columns", PropertyType::Integer,
                             PropertyValue{std::int64_t{8}},
                             "How many frames across the sheet is. With the frame size this turns "
                             "a frame index into a source rectangle.");
            sheetColumns.minimum = 1.0;
            sheetColumns.maximum = 4096.0;

            PropertyDescriptor rate = makeProperty("framesPerSecond", "Frames Per Second",
                                                   PropertyType::Float, PropertyValue{12.0f});
            rate.minimum = 0.0;
            rate.maximum = 240.0;

            // Indices into the sheet, not rectangles. A sheet is a uniform grid in every case
            // anyone authors by hand, an index is far smaller to author, and it is the same
            // arithmetic the tilemap already does. Editable as an ordinary list, so reordering and
            // adding frames needed no new widget.
            PropertyDescriptor frames = makeProperty(
                "frames", "Frames", PropertyType::List, PropertyValue{PropertyValue::ListValue{}},
                "Frame indices into the sheet, in playback order.");
            frames.elementType = PropertyType::Integer;

            // Optional, and ignored unless it is exactly as long as the frame list. A clip that
            // never needed a hold on one frame should not carry a list of identical numbers, and no
            // existing scene has one at all -- so absence keeps working exactly as it did.
            PropertyDescriptor durations = makeProperty(
                "frameDurations", "Frame Durations", PropertyType::List,
                PropertyValue{PropertyValue::ListValue{}},
                "Seconds per frame, one entry per frame. Leave empty to use Frames Per Second for "
                "all of them; a list of a different length is ignored.");
            durations.elementType = PropertyType::Float;

            descriptor.properties = {
                std::move(sheet),
                makeProperty("frameWidth", "Frame Width", PropertyType::Integer,
                             PropertyValue{std::int64_t{32}}, "Frame size in pixels within the sheet."),
                makeProperty("frameHeight", "Frame Height", PropertyType::Integer,
                             PropertyValue{std::int64_t{32}}),
                std::move(sheetColumns),
                std::move(frames),
                std::move(durations),
                std::move(rate),
                makeProperty("loop", "Loop", PropertyType::Boolean, PropertyValue{true},
                             "Off holds the last frame instead of restarting."),
            };
            return descriptor;
        }

        ComponentDescriptor makeLayer(const std::vector<std::string>& layers)
        {
            ComponentDescriptor descriptor;
            descriptor.typeId = BuiltinComponentIds::kLayer;
            descriptor.displayName = "Layer";
            descriptor.category = "Core";

            PropertyDescriptor layer = makeProperty(
                "layer", "Layer", PropertyType::Enum,
                PropertyValue{PropertyValue::EnumValue{layers.empty() ? std::string{kDefaultLayerName}
                                                                      : layers.front()}},
                "Which of the project's render layers this entity belongs to.");
            layer.enumOptions = layers;

            descriptor.properties = {std::move(layer)};
            return descriptor;
        }
    }

    void applyProjectLayers(ComponentRegistry& registry, const std::vector<std::string>& layers)
    {
        // Ignored rather than obeyed: a component whose enum has no options is one nothing can be
        // set to, and leaving the previous list in place is the more useful failure.
        if (layers.empty()) { return; }

        registry.registerComponent(makeLayer(layers));
    }

    void registerBuiltinComponents(ComponentRegistry& registry)
    {
        registry.registerComponent(makeTransform());
        registry.registerComponent(makeSpriteRenderer());
        registry.registerComponent(makeText());
        registry.registerComponent(makeOnScreen());
        for (ComponentDescriptor& descriptor : makeInterface()) { registry.registerComponent(std::move(descriptor)); }
        registry.registerComponent(makeCamera());
        registry.registerComponent(makeAudioSource());
        registry.registerComponent(makeAudioListener());
        registry.registerComponent(makeModelRenderer());
        registry.registerComponent(makeMeshRenderer());
        registry.registerComponent(makeModelAnimation());
        registry.registerComponent(makeFollowJoint());
        registry.registerComponent(makeSceneInclude());
        registry.registerComponent(makeSequence());
        registry.registerComponent(makeTrigger());
        registry.registerComponent(makeParticleEmitter());
        registry.registerComponent(makeBoxCollider());
        registry.registerComponent(makeSphereCollider());
        registry.registerComponent(makeCapsuleCollider());
        registry.registerComponent(makeTilemapCollider());
        registry.registerComponent(makeModelCollider());
        registry.registerComponent(makeOccluder());
        registry.registerComponent(makeRigidBody());
        registry.registerComponent(makeCharacter());
        registry.registerComponent(makeJoint());
        registry.registerComponent(makeVehicle());
        registry.registerComponent(makeWheel());
        registry.registerComponent(makeLight());
        registry.registerComponent(makeTags());
        registry.registerComponent(makeTilemap());
        registry.registerComponent(makeSpriteAnimation());
        registry.registerComponent(makeLayer({kDefaultLayerName}));
    }
}
