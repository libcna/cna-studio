// SPDX-License-Identifier: MS-PL
#include "CNA/Studio/Assets/AssetImporters.hpp"

#include "CNA/Studio/Assets/AssetImporter.hpp"

#include "CNA/Studio/Assets/AudioImport.hpp"
#include "CNA/Studio/Assets/FontImport.hpp"
#include "CNA/Studio/Assets/ModelImport.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <istream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>

namespace CNA::Studio
{
    /** @brief Helpers shared by the sprite-font reader and the facts pass. */
    namespace Detail
    {
        /** @brief Returns the text between `<tag>` and `</tag>`, or an empty string. */
        std::string readTag(const std::string& text, std::string_view tag)
        {
            const std::string open = "<" + std::string{tag} + ">";
            const std::string close = "</" + std::string{tag} + ">";

            const std::size_t start = text.find(open);
            if (start == std::string::npos) { return {}; }

            const std::size_t from = start + open.size();
            const std::size_t end = text.find(close, from);
            if (end == std::string::npos) { return {}; }

            std::string value = text.substr(from, end - from);
            const std::size_t first = value.find_first_not_of(" \t\r\n");
            const std::size_t last = value.find_last_not_of(" \t\r\n");
            if (first == std::string::npos) { return {}; }
            return value.substr(first, last - first + 1);
        }

        /** @brief Parses a number, answering zero rather than throwing on anything else. */
        float toFloat(const std::string& text)
        {
            try { return std::stof(text); }
            catch (const std::exception&) { return 0.0f; }
        }

        /**
         * @brief Turns a `CharacterRegion` bound into a character code.
         *
         * XNA writes these either as the character itself or as an XML entity, and a file written
         * by hand may use either -- so both are read. The space at the start of the usual region
         * is exactly the case that makes the entity form common.
         */
        int toCharacterCode(const std::string& text)
        {
            if (text.empty()) { return 0; }

            if (text.size() > 3 && text.rfind("&#", 0) == 0 && text.back() == ';')
            {
                const bool hexadecimal = text[2] == 'x' || text[2] == 'X';
                try
                {
                    return std::stoi(text.substr(hexadecimal ? 3 : 2, text.size() - (hexadecimal ? 4 : 3)),
                                     nullptr, hexadecimal ? 16 : 10);
                }
                catch (const std::exception&) { return 0; }
            }
            return static_cast<unsigned char>(text.front());
        }

        /**
         * @brief Merges @p facts into @p record's sidecar, but only where a value would change.
         *
         * @return True when something was written.
         */
        bool writeFactsIfChanged(AssetDatabase& assets, const AssetRecord& record,
                                 const JsonValue& facts);

        /**
         * @brief What a `.spritefont` says about itself, as a facts object.
         *
         * Each of these takes a path and a settings object and returns JSON, and is therefore
         * callable from a worker thread -- which is what lets importing happen off the frame
         * (`plan.md` STUDIO-10011). None of them touches the database, compares against what is on
         * record, or writes anything.
         *
         * @return The facts, the reason there are none, or neither when the file is simply not one
         *         this reads (`plan.md` STUDIO-10013).
         */
        StudioImportedFacts gatherSpriteFontFacts(const std::string& absolutePath,
                                                  const JsonValue& settings);

        /**
         * @brief What a TrueType or OpenType file's tables say about itself.
         *
         * See gatherSpriteFontFacts(). Distinct from that one and not a variant of it: a
         * `.spritefont` is a description whose every field is settled, and a `.ttf` is the typeface
         * with nothing settled at all (`plan.md` STUDIO-10006).
         */
        StudioImportedFacts gatherFontFacts(const std::string& absolutePath,
                                            const JsonValue& settings);

        /** @brief What an image's header says about itself. See gatherSpriteFontFacts(). */
        StudioImportedFacts gatherTextureFacts(const std::string& absolutePath,
                                               const JsonValue& settings);

        /**
         * @brief What a model file says about itself. See gatherSpriteFontFacts().
         *
         * The most expensive gather the editor has, because glTF states none of these in a header
         * -- a triangle count is the sum of every primitive's, so the whole file has to be read to
         * find it. That cost is the reason `StudioImportQueue` exists.
         */
        StudioImportedFacts gatherModelFacts(const std::string& absolutePath,
                                             const JsonValue& settings);

        /**
         * @brief What an audio file's header says about itself. See gatherSpriteFontFacts().
         *
         * One reader for both audio types, because a `.wav` and an `.ogg` answer the same
         * questions and the split between `SoundEffect` and `Song` is about how a *game* uses
         * them, not about what is in the file.
         */
        StudioImportedFacts gatherAudioFacts(const std::string& absolutePath,
                                             const JsonValue& settings);
    }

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

        ComponentDescriptor makeTextureImporter()
        {
            ComponentDescriptor descriptor;
            descriptor.typeId = ImporterIds::kTexture;
            descriptor.displayName = "Texture Importer";
            descriptor.category = "Import";

            PropertyDescriptor wrap = makeProperty("wrapMode", "Wrap Mode", PropertyType::Enum,
                                                   PropertyValue{PropertyValue::EnumValue{"Auto"}},
                                                   "What is beyond the edge: the last pixel (Clamp), the "
                                                   "picture again (Wrap), or mirrored. Auto is Clamp for "
                                                   "sprites and Wrap on models.");
            wrap.enumOptions = {"Auto", "Clamp", "Wrap", "Mirror"};

            PropertyDescriptor filter = makeProperty("filterMode", "Filter Mode", PropertyType::Enum,
                                                     PropertyValue{PropertyValue::EnumValue{"Linear"}},
                                                     "Point keeps pixel art crisp; Linear smooths; "
                                                     "Anisotropic keeps floors sharp far away.");
            filter.enumOptions = {"Point", "Linear", "Anisotropic"};

            // Spelled as XNA's TextureProcessorOutputFormat spells it. XNA's third option,
            // NoChange, is deliberately missing: it means "keep the source bitmap's own format",
            // and Studio's only decoder produces eight-bit RGBA whatever it is handed -- so it
            // would be a choice with one outcome, which is a place for a user to look for
            // behaviour that is not there (`plan.md` STUDIO-10003).
            PropertyDescriptor output = makeProperty("outputFormat", "Output Format",
                                                     PropertyType::Enum,
                                                     PropertyValue{PropertyValue::EnumValue{"Color"}},
                                                     "Color is eight bits a channel. DxtCompressed "
                                                     "is block compression -- DXT1 without alpha at "
                                                     "an eighth the size, DXT5 with it at a quarter "
                                                     "-- and needs both edges to be a multiple of 4.");
            output.enumOptions = {"Color", "DxtCompressed"};

            const auto fact = [](std::string name, std::string display, PropertyType type,
                                 PropertyValue defaultValue, std::string tooltip) {
                PropertyDescriptor property = makeProperty(std::move(name), std::move(display), type,
                                                           std::move(defaultValue), std::move(tooltip));
                property.readOnly = true;
                return property;
            };

            descriptor.properties = {
                std::move(wrap),
                std::move(filter),
                std::move(output),
                makeProperty("srgbRead", "sRGB Read", PropertyType::Boolean,
                             PropertyValue{false},
                             "Whether the hardware converts this texture from sRGB to linear as it "
                             "samples it. Off is XNA's own behaviour -- it renders in gamma space, "
                             "so the bytes are sampled as they stand -- and off is also the only "
                             "correct answer for a normal map, a mask or a lookup table."),
                makeProperty("generateMipmaps", "Generate Mipmaps", PropertyType::Boolean,
                             PropertyValue{false},
                             "Smaller copies for when the picture is drawn small, so that it does "
                             "not flicker. Costs a third more memory; 2D art drawn at its own size "
                             "needs none."),
                makeProperty("premultiplyAlpha", "Premultiply Alpha", PropertyType::Boolean,
                             PropertyValue{true},
                             "XNA's SpriteBatch defaults to premultiplied blending, so this is on "
                             "by default; turning it off means also passing NonPremultiplied when "
                             "drawing, or the edges of every sprite will halo."),

                // Read-only, because these are facts about the file rather than choices about it.
                // Shown because "why is this sprite blurry" is usually answered by its size, and
                // because the other two are what decide whether the format above can be given.
                fact("pixelSize", "Pixel Size", PropertyType::Vector2, PropertyValue{StudioVector2{}},
                     "Read from the file's header. Zero means the format is one Studio cannot "
                     "measure yet."),
                fact("sourceFormat", "Source Format", PropertyType::String, PropertyValue{std::string{}},
                     "Read from the file's magic bytes rather than its name, so a renamed file "
                     "reports what it actually is."),
                fact("sourceAlpha", "Source Alpha", PropertyType::Boolean, PropertyValue{false},
                     "Whether the file's encoding carries an alpha channel -- not whether any "
                     "pixel uses it. This is what decides DXT1 against DXT5."),
            };

            descriptor.unique = true;
            return descriptor;
        }

        ComponentDescriptor makeSpriteFontImporter()
        {
            ComponentDescriptor descriptor;
            descriptor.typeId = ImporterIds::kSpriteFont;
            descriptor.displayName = "Sprite Font Importer";
            descriptor.category = "Import";

            // Every field here is read-only, and that is the design rather than an omission. A
            // `.spritefont` is the content pipeline's own input: it already declares the font, the
            // size, the spacing and the character range, and an editable copy in the sidecar would
            // be a second answer to a question the build asks the file. So the editor reports what
            // the file says instead -- which is the part a person actually wants, since "what font
            // is this and does it cover the characters I need" is otherwise an XML file away.
            const auto fact = [](std::string name, std::string display, PropertyType type,
                                 PropertyValue defaultValue, std::string tooltip) {
                PropertyDescriptor property = makeProperty(std::move(name), std::move(display), type,
                                                           std::move(defaultValue), std::move(tooltip));
                property.readOnly = true;
                return property;
            };

            descriptor.properties = {
                fact("fontName", "Font", PropertyType::String, PropertyValue{std::string{}},
                     "The typeface the .spritefont asks the content pipeline to rasterise."),
                fact("pointSize", "Size", PropertyType::Float, PropertyValue{0.0f}, "In points."),
                fact("spacing", "Spacing", PropertyType::Float, PropertyValue{0.0f},
                     "Extra horizontal space between glyphs, in pixels."),
                fact("useKerning", "Kerning", PropertyType::Boolean, PropertyValue{true},
                     "Whether the pipeline applies the font's own kerning pairs."),
                fact("characterRange", "Characters", PropertyType::String, PropertyValue{std::string{}},
                     "The first CharacterRegion the file declares, as a code range. Answers "
                     "\"why does this text render as boxes\" without opening the XML."),
            };
            return descriptor;
        }

        /**
         * @brief The facts both audio importers report, which are the same facts.
         *
         * Shared rather than written twice: a `.wav` and an `.ogg` answer identical questions, and
         * two copies of one list is how they come to disagree about a name.
         */
        std::vector<PropertyDescriptor> audioFacts()
        {
            const auto fact = [](std::string name, std::string display, PropertyType type,
                                 PropertyValue defaultValue, std::string tooltip) {
                PropertyDescriptor property = makeProperty(std::move(name), std::move(display), type,
                                                           std::move(defaultValue), std::move(tooltip));
                property.readOnly = true;
                return property;
            };

            return {
                fact("sourceFormat", "Source Format", PropertyType::String, PropertyValue{std::string{}},
                     "Read from the file's magic bytes rather than its name: WAV, FLAC, MP3 or "
                     "Ogg Vorbis."),
                fact("duration", "Duration", PropertyType::String, PropertyValue{std::string{}}, ""),
                fact("sampleRate", "Sample Rate", PropertyType::Integer, PropertyValue{0}, "In hertz."),
                fact("channels", "Channels", PropertyType::Integer, PropertyValue{0},
                     "One is mono, which is what XNA needs for a sound to be positioned in 3D; a "
                     "stereo clip plays as-is wherever the listener is."),
                fact("decodedBytes", "In Memory", PropertyType::Integer, PropertyValue{0},
                     "What this occupies once decoded, which is what Load Into Memory costs. The "
                     "file size does not say: a three-minute Ogg is four megabytes on disk and "
                     "forty in memory."),
            };
        }

        PropertyDescriptor importVolumeProperty()
        {
            PropertyDescriptor volume = makeProperty("importVolume", "Import Volume",
                                                     PropertyType::Float, PropertyValue{1.0f},
                                                     "How loud this sound is wherever it is played, "
                                                     "beside the volume of whoever plays it: one "
                                                     "that is simply too loud is mended here.");
            volume.minimum = 0.0;
            volume.maximum = 1.0;
            return volume;
        }

        PropertyDescriptor loadIntoMemoryProperty()
        {
            return makeProperty("loadIntoMemory", "Load Into Memory", PropertyType::Boolean,
                                PropertyValue{true},
                                "Off streams the clip from disk instead, which is right for music-"
                                "length audio and wrong for a footstep. Recorded for the content "
                                "build; Studio streams nothing itself. \"In Memory\" below is what "
                                "the decision costs.");
        }

        /**
         * @brief The font importer: a typeface, and the decisions nobody has made about it yet.
         *
         * Every editable field here is one a `.spritefont` would have *declared* -- which is the
         * whole difference between the two importers. The sprite-font importer reports what the
         * description settled; this one asks, because a `.ttf` settles nothing
         * (`plan.md` STUDIO-10006).
         */
        ComponentDescriptor makeFontImporter()
        {
            ComponentDescriptor descriptor;
            descriptor.typeId = ImporterIds::kFont;
            descriptor.displayName = "Font Importer";
            descriptor.category = "Import";

            PropertyDescriptor pointSize = makeProperty("pointSize", "Size", PropertyType::Float,
                                                        PropertyValue{16.0f},
                                                        "In points, measured against the font's own "
                                                        "design grid. A font becomes a bitmap at "
                                                        "build time, so this is chosen once here "
                                                        "rather than per draw -- the same bargain "
                                                        "XNA's .spritefont makes.");
            pointSize.minimum = 1.0;
            pointSize.maximum = 512.0;

            PropertyDescriptor first = makeProperty("firstCharacter", "First Character",
                                                    PropertyType::Integer, PropertyValue{32},
                                                    "The first character code to rasterise. 32 is "
                                                    "the space, which is where XNA's usual region "
                                                    "starts.");
            first.minimum = 0.0;
            first.maximum = 0x10FFFF;

            PropertyDescriptor last = makeProperty("lastCharacter", "Last Character",
                                                   PropertyType::Integer, PropertyValue{126},
                                                   "Inclusive. 126 is '~', the end of printable "
                                                   "ASCII. Widening this costs atlas space per "
                                                   "character, which is why it is a choice.");
            last.minimum = 0.0;
            last.maximum = 0x10FFFF;

            const auto fact = [](std::string name, std::string display, PropertyType type,
                                 PropertyValue defaultValue, std::string tooltip) {
                PropertyDescriptor property = makeProperty(std::move(name), std::move(display), type,
                                                           std::move(defaultValue), std::move(tooltip));
                property.readOnly = true;
                return property;
            };

            descriptor.properties = {
                std::move(pointSize),
                std::move(first),
                std::move(last),
                makeProperty("spacing", "Spacing", PropertyType::Float, PropertyValue{0.0f},
                             "Extra horizontal space between glyphs, in pixels. Negative tightens."),
                makeProperty("useKerning", "Kerning", PropertyType::Boolean, PropertyValue{true},
                             "Applies the font's own kerning pairs. Does nothing at all when the "
                             "font carries none -- see Has Kerning below."),

                fact("family", "Family", PropertyType::String, PropertyValue{std::string{}},
                     "The typeface's own name, from its name table rather than from the file name."),
                fact("style", "Style", PropertyType::String, PropertyValue{std::string{}},
                     "The style within the family: Regular, Bold Italic, and so on."),
                fact("sourceFormat", "Source Format", PropertyType::String, PropertyValue{std::string{}},
                     "TrueType, OpenType (CFF outlines), or a TrueType Collection."),
                fact("glyphCount", "Glyphs", PropertyType::Integer, PropertyValue{0},
                     "How many the font holds. Not how many your character range uses."),
                fact("unitsPerEm", "Units Per Em", PropertyType::Integer, PropertyValue{0},
                     "The font's design grid, usually 1000 or 2048. It is what Size is measured "
                     "against, so an unusual grid is what explains a font rendering at a size "
                     "nobody expected."),
                fact("hasKerning", "Has Kerning", PropertyType::Boolean, PropertyValue{false},
                     "Whether the font carries kerning pairs at all. When it does not, the Kerning "
                     "box above changes nothing, which is otherwise indistinguishable from a bug."),
            };

            descriptor.unique = true;
            return descriptor;
        }

        ComponentDescriptor makeSoundEffectImporter()
        {
            ComponentDescriptor descriptor;
            descriptor.typeId = ImporterIds::kSoundEffect;
            descriptor.displayName = "Sound Effect Importer";
            descriptor.category = "Import";

            descriptor.properties = {importVolumeProperty(), loadIntoMemoryProperty()};
            for (PropertyDescriptor& property : audioFacts())
            {
                descriptor.properties.push_back(std::move(property));
            }
            return descriptor;
        }

        /**
         * @brief The Song importer, which had a type id and no descriptor at all.
         *
         * `AssetDatabase` has assigned `CNA.SongImporter` to every `.ogg`, `.mp3` and `.flac` since
         * it was written, and nothing registered one -- so the inspector told a user that the
         * importer for their music "is not registered in this build", which is true and reads as a
         * broken installation (`plan.md` STUDIO-10005).
         *
         * Its settings are the sound effect's. The split between the two types is about how a
         * *game* uses a clip -- `SoundEffect` is loaded and fired, `Song` is streamed through the
         * media player -- and not about what is in the file, so the questions are the same ones.
         */
        ComponentDescriptor makeSongImporter()
        {
            ComponentDescriptor descriptor;
            descriptor.typeId = ImporterIds::kSong;
            descriptor.displayName = "Song Importer";
            descriptor.category = "Import";

            descriptor.properties = {importVolumeProperty(), loadIntoMemoryProperty()};
            for (PropertyDescriptor& property : audioFacts())
            {
                descriptor.properties.push_back(std::move(property));
            }
            return descriptor;
        }

        ComponentDescriptor makeModelImporter()
        {
            ComponentDescriptor descriptor;
            descriptor.typeId = ImporterIds::kModel;
            descriptor.displayName = "Model Importer";
            descriptor.category = "Import";

            PropertyDescriptor scale = makeProperty("scaleFactor", "Scale Factor",
                                                    PropertyType::Float, PropertyValue{1.0f},
                                                    "Applied at import, so a model authored in "
                                                    "centimetres does not need scaling on every "
                                                    "entity that uses it.");
            scale.minimum = 0.0001;
            scale.maximum = 10000.0;

            // What the file says about itself, read by `Detail::gatherModelFacts`. Read-only for
            // the reason the sprite font's are: these are answers taken from the file, and an
            // editable copy would be a second answer to a settled question. They are also the only
            // way to tell a model that imported cleanly from one whose geometry was skipped --
            // "0 triangles" beside a 4 MB file is the whole diagnosis.
            const auto fact = [](std::string name, std::string display, PropertyType type,
                                 PropertyValue defaultValue, std::string tooltip) {
                PropertyDescriptor property = makeProperty(std::move(name), std::move(display), type,
                                                           std::move(defaultValue), std::move(tooltip));
                property.readOnly = true;
                return property;
            };

            PropertyDescriptor normals = makeProperty("normals", "Normals", PropertyType::Enum,
                                                      PropertyValue{PropertyValue::EnumValue{"Import"}},
                                                      "Import keeps the file's own, which are "
                                                      "decisions the artist made. Calculate throws "
                                                      "them away and computes flat ones, which is "
                                                      "for a file whose normals are wrong -- it "
                                                      "duplicates every vertex per face, so the "
                                                      "mesh gets larger and looks faceted.");
            normals.enumOptions = {"Import", "Calculate"};

            descriptor.properties = {
                std::move(scale),
                makeProperty("importMaterials", "Import Materials", PropertyType::Boolean,
                             PropertyValue{true},
                             "Off brings the shape in without the file's materials, for a model "
                             "that is going to be materialled in the editor anyway."),
                std::move(normals),
                fact("meshCount", "Meshes", PropertyType::Integer, PropertyValue{0},
                     "Drawable parts -- one per glTF primitive, since a primitive is the largest "
                     "span with a single material."),
                fact("vertexCount", "Vertices", PropertyType::Integer, PropertyValue{0}, ""),
                fact("triangleCount", "Triangles", PropertyType::Integer, PropertyValue{0}, ""),
                fact("materialCount", "Materials", PropertyType::Integer, PropertyValue{0}, ""),
                // Was an "Import Animations" checkbox that nothing read. A count is the same
                // information told truthfully: a control that does nothing teaches a user that the
                // editor lies, which is worse than the gap it stands in for (STUDIO-10004).
                fact("animationCount", "Animations", PropertyType::Integer, PropertyValue{0},
                     "How many the file carries. Studio does not import animations yet, so this "
                     "is what would be lost by baking this model into a build today."),
                // The number the importer has always counted and never shown. "0 triangles" beside
                // a 4 MB file diagnoses one kind of silent loss; this diagnoses the other.
                fact("skippedPrimitives", "Skipped", PropertyType::Integer, PropertyValue{0},
                     "Primitives left out because they are lines or points rather than triangles. "
                     "Anything but zero means this model is not all here."),
                fact("modelSize", "Size", PropertyType::Vector3, PropertyValue{StudioVector3{}},
                     "The model's extent in world units, after Scale Factor. Answers \"why is this "
                     "thing the size of a building\" without placing it in a scene first."),
            };
            return descriptor;
        }
    }

    namespace
    {
        /**
         * @brief Reads a JPEG's size by walking its segments, @p stream positioned after the header.
         *
         * A JPEG has no fixed offset to walk to: the dimensions live in a "start of frame" segment
         * that sits after an arbitrary chain of others -- quantisation tables, application data,
         * comments -- each carrying its own length. Walking them is the only way, which is why this
         * takes the stream rather than the fixed header block every other format is read from.
         *
         * Returns nothing on anything unexpected. A file that turns out not to be a JPEG after all
         * is a size the editor does not know, not an error worth stopping an import for.
         */
        std::optional<ImageSize> readJpegSize(std::istream& stream)
        {
            const auto readByte = [&]() -> int {
                const int value = stream.get();
                return stream ? value : -1;
            };

            // Back to just after the two-byte start-of-image marker, since the caller read a whole
            // header block looking for signatures.
            stream.clear();
            stream.seekg(2, std::ios::beg);

            // Bounded rather than "until it works": a corrupt file can otherwise send this walking
            // for as long as the file is long, and a stuck importer is worse than an unknown size.
            constexpr int kMaximumSegments = 256;

            for (int segment = 0; segment < kMaximumSegments; ++segment)
            {
                // Segments start with 0xFF, and any number of 0xFF bytes is legal padding before
                // the marker itself.
                int marker = readByte();
                while (marker == 0xFF) { marker = readByte(); }
                if (marker < 0) { return std::nullopt; }

                // Standalone markers carry no length: restart intervals and the start of image.
                if ((marker >= 0xD0 && marker <= 0xD9) || marker == 0x01) { continue; }

                const int lengthHigh = readByte();
                const int lengthLow = readByte();
                if (lengthHigh < 0 || lengthLow < 0) { return std::nullopt; }

                const int length = (lengthHigh << 8) | lengthLow;
                if (length < 2) { return std::nullopt; }

                // The start-of-frame markers, of which there are many -- baseline, progressive,
                // lossless, arithmetic-coded -- and every one of them carries the size in the same
                // place. 0xC4, 0xC8 and 0xCC are not frames: they are Huffman tables, JPEG-LS
                // extensions and arithmetic-coding tables.
                const bool isStartOfFrame = marker >= 0xC0 && marker <= 0xCF && marker != 0xC4
                                            && marker != 0xC8 && marker != 0xCC;

                if (isStartOfFrame)
                {
                    std::array<char, 5> frame{};
                    stream.read(frame.data(), static_cast<std::streamsize>(frame.size()));
                    if (stream.gcount() < static_cast<std::streamsize>(frame.size()))
                    {
                        return std::nullopt;
                    }

                    const auto at = [&](std::size_t index) {
                        return static_cast<int>(static_cast<unsigned char>(frame[index]));
                    };

                    // One byte of sample precision, then height and width, big-endian and in that
                    // order -- the reverse of PNG's, which is the classic way to get this wrong.
                    const int height = (at(1) << 8) | at(2);
                    const int width = (at(3) << 8) | at(4);
                    if (width <= 0 || height <= 0) { return std::nullopt; }
                    return ImageSize{width, height};
                }

                stream.seekg(length - 2, std::ios::cur);
                if (!stream) { return std::nullopt; }
            }
            return std::nullopt;
        }
    }

    namespace
    {
        /**
         * @brief Whether a paletted PNG carries a `tRNS` chunk, which is where its alpha lives.
         *
         * Colour type 3 is the one case a PNG's fixed header cannot answer: the palette entries
         * themselves are opaque, and transparency arrives later in an optional chunk. That chunk is
         * required to appear before the first `IDAT`, so the walk is bounded by the image data
         * rather than by the end of the file -- a hundred-megabyte PNG costs the same few reads as
         * a small one.
         */
        bool pngPaletteHasTransparency(std::istream& stream)
        {
            stream.clear();
            stream.seekg(8, std::ios::beg);

            // Bounded twice over: by `IDAT` and by a chunk count, because a file whose lengths are
            // nonsense can otherwise send this round a loop that seeks nowhere.
            for (int chunk = 0; chunk < 64; ++chunk)
            {
                std::array<char, 8> header{};
                stream.read(header.data(), static_cast<std::streamsize>(header.size()));
                if (stream.gcount() < static_cast<std::streamsize>(header.size())) { return false; }

                const auto byteAt = [&](std::size_t index) {
                    return static_cast<std::uint32_t>(static_cast<unsigned char>(header[index]));
                };
                const std::uint32_t length = (byteAt(0) << 24) | (byteAt(1) << 16)
                                             | (byteAt(2) << 8) | byteAt(3);
                const std::string type{header.data() + 4, 4};

                if (type == "tRNS") { return true; }
                if (type == "IDAT" || type == "IEND") { return false; }

                // The length, then the four-byte CRC that follows every chunk.
                stream.seekg(static_cast<std::streamoff>(length) + 4, std::ios::cur);
                if (!stream) { return false; }
            }
            return false;
        }
    }

    std::optional<ImageDescription> readImageDescription(const std::string& absolutePath,
                                                         std::string* outProblem)
    {
        const auto refuse = [&](const char* reason) -> std::optional<ImageDescription> {
            // Only set when the file *claimed* to be one of the three. A file that is simply not an
            // image leaves this empty and is declined rather than reported (STUDIO-10013).
            if (outProblem != nullptr) { *outProblem = reason; }
            return std::nullopt;
        };

        std::ifstream stream{absolutePath, std::ios::binary};
        if (!stream) { return std::nullopt; }

        std::array<char, 32> header{};
        stream.read(header.data(), static_cast<std::streamsize>(header.size()));
        const std::size_t read = static_cast<std::size_t>(stream.gcount());

        const auto byteAt = [&](std::size_t index) {
            return static_cast<std::uint32_t>(static_cast<unsigned char>(header[index]));
        };

        // PNG: an 8-byte signature, then an IHDR chunk whose first two fields are the width and
        // the height, big-endian. Fixed offsets, so no parsing is needed.
        static const std::array<unsigned char, 8> kPngSignature{0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
        if (read >= 8)
        {
            bool isPng = true;
            for (std::size_t index = 0; index < kPngSignature.size(); ++index)
            {
                if (byteAt(index) != kPngSignature[index]) { isPng = false; break; }
            }

            if (isPng && read < 26)
            {
                // The signature is there and the IHDR is not, which is a PNG somebody truncated --
                // a copy that stopped, a download that failed -- and is exactly the case that used
                // to be indistinguishable from "this is not an image".
                return refuse("it starts as a PNG but its header stops short, so the file is "
                              "truncated or corrupt");
            }

            if (isPng)
            {
                const auto bigEndian = [&](std::size_t at) {
                    return static_cast<int>((byteAt(at) << 24) | (byteAt(at + 1) << 16)
                                            | (byteAt(at + 2) << 8) | byteAt(at + 3));
                };

                ImageDescription description;
                description.format = "PNG";
                description.width = bigEndian(16);
                description.height = bigEndian(20);

                // IHDR byte 9, which is offset 25: 0 grey, 2 RGB, 3 palette, 4 grey+alpha,
                // 6 RGBA. Only the palette needs looking further.
                const std::uint32_t colorType = byteAt(25);
                description.hasAlphaChannel =
                    colorType == 4 || colorType == 6
                    || (colorType == 3 && pngPaletteHasTransparency(stream));
                return description;
            }
        }

        // JPEG: no fixed offsets at all. The size lives in a "start of frame" segment somewhere
        // after a chain of others whose lengths have to be walked -- which is why this needs the
        // stream rather than the header block above. JPEG has no alpha channel in any of its
        // forms, so there is nothing to look for.
        if (read >= 2 && byteAt(0) == 0xFF && byteAt(1) == 0xD8)
        {
            const std::optional<ImageSize> size = readJpegSize(stream);
            if (!size)
            {
                return refuse("it starts as a JPEG but no frame header could be found in it, so "
                              "the file is truncated or corrupt");
            }
            return ImageDescription{size->width, size->height, "JPEG", false};
        }

        // BMP: "BM", then a DIB header whose width and height are little-endian at fixed offsets.
        // The height is signed and negative for a top-down image, so its magnitude is what counts.
        if (read >= 2 && byteAt(0) == 'B' && byteAt(1) == 'M' && read < 26)
        {
            return refuse("it starts as a BMP but its header stops short, so the file is truncated "
                          "or corrupt");
        }

        if (read >= 26 && byteAt(0) == 'B' && byteAt(1) == 'M')
        {
            const auto littleEndian = [&](std::size_t at) {
                return static_cast<std::int32_t>(byteAt(at) | (byteAt(at + 1) << 8)
                                                 | (byteAt(at + 2) << 16) | (byteAt(at + 3) << 24));
            };

            ImageDescription description;
            description.format = "BMP";
            description.width = static_cast<int>(littleEndian(18));
            const std::int32_t height = littleEndian(22);
            description.height = static_cast<int>(height < 0 ? -height : height);

            // Bit count, at offset 28. Thirty-two bits is the only BMP depth with a fourth
            // channel; a `BITMAPINFOHEADER` leaves it undefined and a `BITMAPV4HEADER` gives it a
            // mask, and neither distinction changes the answer to "may this be DXT1".
            if (read >= 30)
            {
                const std::uint32_t bitCount = byteAt(28) | (byteAt(29) << 8);
                description.hasAlphaChannel = bitCount == 32;
            }
            return description;
        }

        return std::nullopt;
    }

    std::optional<ImageSize> readImageSize(const std::string& absolutePath)
    {
        // The size is the part of the description that had a caller first, and most of them still
        // want only that. Kept as its own name rather than making every one of them reach past a
        // format and an alpha flag they have no use for.
        const std::optional<ImageDescription> description = readImageDescription(absolutePath);
        if (!description) { return std::nullopt; }
        return ImageSize{description->width, description->height};
    }

    bool Detail::writeFactsIfChanged(AssetDatabase& assets, const AssetRecord& record,
                                     const JsonValue& facts)
    {
        // Compared before writing, so that opening a project twice produces no diff. That is the
        // rule every facts pass follows, and the one that keeps `--headless` safe to run against a
        // repository you want left alone -- which is why it is one function rather than a passage
        // copied into each of them.
        bool unchanged = true;
        for (const auto& [name, value] : facts.getMembers())
        {
            if (Json::write(record.importerSettings[name], false) != Json::write(value, false))
            {
                unchanged = false;
                break;
            }
        }
        if (unchanged) { return false; }

        AssetRecord* mutableRecord = assets.findMutable(record.id);
        if (mutableRecord == nullptr) { return false; }

        if (mutableRecord->importerSettings.isNull())
        {
            mutableRecord->importerSettings = JsonValue::makeObject();
        }
        for (const auto& [name, value] : facts.getMembers())
        {
            mutableRecord->importerSettings.set(name, value);
        }
        assets.writeSidecar(record.id);
        return true;
    }

    StudioImportedFacts Detail::gatherSpriteFontFacts(const std::string& absolutePath,
                                                      const JsonValue&)
    {
        // The one importer with no failure mode worth reporting, and saying so is better than
        // inventing one: a `.spritefont` is XML the content pipeline writes, and a file that does
        // not carry `<Asset` and `FontDescription` is not a broken sprite font, it is not a sprite
        // font. Anything past that structural check reads as absent fields rather than as an error.
        const std::optional<SpriteFontDescription> description =
            readSpriteFontDescription(absolutePath);
        if (!description) { return {}; }

        JsonValue facts = JsonValue::makeObject();
        facts.set("fontName", JsonValue{description->fontName});
        facts.set("pointSize", JsonValue{static_cast<double>(description->pointSize)});
        facts.set("spacing", JsonValue{static_cast<double>(description->spacing)});
        facts.set("useKerning", JsonValue{description->useKerning});
        facts.set("characterRange", JsonValue{std::to_string(description->firstCharacter) + "-"
                                              + std::to_string(description->lastCharacter)});
        return StudioImportedFacts{std::move(facts), {}};
    }

    StudioImportedFacts Detail::gatherModelFacts(const std::string& absolutePath,
                                                 const JsonValue& settings)
    {
        // Gathered with the settings, because every one of them changes what the answers *are*: a
        // size measured at scale 1.0 beside a scale factor of 100, or a vertex count taken with
        // the file's normals beside a "Normals: Calculate" that triples it, would each be two
        // answers to one question -- which is the thing the fact/setting split exists to prevent.
        // The facts describe what this asset imports as, not what the file would yield to somebody
        // else's settings.
        std::string problem;
        const std::optional<ModelDescription> description =
            readModelDescription(absolutePath, ModelImportSettings::fromJson(settings), &problem);
        if (!description) { return StudioImportedFacts{JsonValue{}, std::move(problem)}; }

        JsonValue facts = JsonValue::makeObject();
        facts.set("meshCount", JsonValue{static_cast<double>(description->partCount)});
        facts.set("vertexCount", JsonValue{static_cast<double>(description->vertexCount)});
        facts.set("triangleCount", JsonValue{static_cast<double>(description->triangleCount)});
        facts.set("materialCount", JsonValue{static_cast<double>(description->materialCount)});
        facts.set("animationCount", JsonValue{static_cast<double>(description->animationCount)});
        facts.set("skippedPrimitives",
                  JsonValue{static_cast<double>(description->skippedPrimitives)});
        facts.set("modelSize", PropertyValue{description->size}.toJson());
        return StudioImportedFacts{std::move(facts), {}};
    }

    StudioImportedFacts Detail::gatherFontFacts(const std::string& absolutePath, const JsonValue&)
    {
        std::string problem;
        const std::optional<StudioFontDescription> description =
            readFontDescription(absolutePath, &problem);
        if (!description) { return StudioImportedFacts{JsonValue{}, std::move(problem)}; }

        JsonValue facts = JsonValue::makeObject();
        facts.set("family", JsonValue{description->family});
        facts.set("style", JsonValue{description->style});
        facts.set("sourceFormat", JsonValue{description->format});
        facts.set("glyphCount", JsonValue{static_cast<double>(description->glyphCount)});
        facts.set("unitsPerEm", JsonValue{static_cast<double>(description->unitsPerEm)});
        facts.set("hasKerning", JsonValue{description->hasKerning});
        return StudioImportedFacts{std::move(facts), {}};
    }

    StudioImportedFacts Detail::gatherAudioFacts(const std::string& absolutePath, const JsonValue&)
    {
        std::string problem;
        const std::optional<StudioAudioDescription> description =
            readAudioDescription(absolutePath, &problem);
        if (!description) { return StudioImportedFacts{JsonValue{}, std::move(problem)}; }

        JsonValue facts = JsonValue::makeObject();
        facts.set("sourceFormat", JsonValue{description->format});
        facts.set("duration", JsonValue{studioDescribeDuration(description->durationSeconds)});
        facts.set("sampleRate", JsonValue{static_cast<double>(description->sampleRate)});
        facts.set("channels", JsonValue{static_cast<double>(description->channels)});
        facts.set("decodedBytes", JsonValue{static_cast<double>(description->decodedBytes)});
        return StudioImportedFacts{std::move(facts), {}};
    }

    std::optional<SpriteFontDescription> readSpriteFontDescription(const std::string& path)
    {
        std::ifstream stream{path, std::ios::binary};
        if (!stream) { return std::nullopt; }

        std::ostringstream buffer;
        buffer << stream.rdbuf();
        const std::string text = buffer.str();

        // The one structural check. Without it any XML file with a <Size> element would be read as
        // a sprite font, and the inspector would report confident nonsense about it. Matched on the
        // suffix because XNA writes `Graphics:FontDescription` while hand-written and
        // MonoGame-flavoured files often say `SpriteFontDescription`; both are the same asset.
        if (text.find("<Asset") == std::string::npos
            || text.find("FontDescription") == std::string::npos)
        {
            return std::nullopt;
        }

        SpriteFontDescription description;
        description.fontName = Detail::readTag(text, "FontName");

        const std::string size = Detail::readTag(text, "Size");
        if (!size.empty()) { description.pointSize = Detail::toFloat(size); }

        const std::string spacing = Detail::readTag(text, "Spacing");
        if (!spacing.empty()) { description.spacing = Detail::toFloat(spacing); }

        const std::string kerning = Detail::readTag(text, "UseKerning");
        if (!kerning.empty()) { description.useKerning = kerning != "false" && kerning != "False"; }

        description.firstCharacter = Detail::toCharacterCode(Detail::readTag(text, "Start"));
        description.lastCharacter = Detail::toCharacterCode(Detail::readTag(text, "End"));
        return description;
    }

    namespace
    {
        /**
         * @brief A built-in importer: an id, the type it claims, and the reader it delegates to.
         *
         * The readers stay here, beside the libraries they need. What moved was *who decides which
         * one runs* (`plan.md` STUDIO-10002), and then what a reader is *given*: a path and a
         * settings object, so it can run on a worker (STUDIO-10011).
         */
        class BuiltinImporter final : public StudioAssetImporter
        {
        public:
            using Reader = StudioImportedFacts (*)(const std::string&, const JsonValue&);

            BuiltinImporter(std::string_view importerId, AssetType type, Reader reader)
                : id_(importerId), type_(type), reader_(reader)
            {
            }

            [[nodiscard]] std::string_view id() const override { return id_; }

            [[nodiscard]] bool handles(AssetType type) const override { return type == type_; }

            [[nodiscard]] StudioImportedFacts gatherFacts(const std::string& absolutePath,
                                                          const JsonValue& settings) const override
            {
                return reader_ != nullptr ? reader_(absolutePath, settings) : StudioImportedFacts{};
            }

        private:
            std::string id_;
            AssetType type_;
            Reader reader_;
        };
    }

    void registerBuiltinAssetImporters(StudioImporterRegistry& registry)
    {
        (void)registry.add(std::make_unique<BuiltinImporter>(
            ImporterIds::kTexture, AssetType::Texture2D, &Detail::gatherTextureFacts));
        (void)registry.add(std::make_unique<BuiltinImporter>(
            ImporterIds::kSpriteFont, AssetType::SpriteFont, &Detail::gatherSpriteFontFacts));
        (void)registry.add(std::make_unique<BuiltinImporter>(
            ImporterIds::kFont, AssetType::Font, &Detail::gatherFontFacts));
        (void)registry.add(std::make_unique<BuiltinImporter>(
            ImporterIds::kModel, AssetType::Model, &Detail::gatherModelFacts));
        (void)registry.add(std::make_unique<BuiltinImporter>(
            ImporterIds::kSoundEffect, AssetType::SoundEffect, &Detail::gatherAudioFacts));
        (void)registry.add(std::make_unique<BuiltinImporter>(
            ImporterIds::kSong, AssetType::Song, &Detail::gatherAudioFacts));
    }

    const StudioImporterRegistry& getBuiltinAssetImporters()
    {
        // Built once. The built-ins are fixed for a build, and a registry rebuilt per call would
        // allocate three importers per asset.
        static const StudioImporterRegistry registry = [] {
            StudioImporterRegistry built;
            registerBuiltinAssetImporters(built);
            return built;
        }();
        return registry;
    }

    bool studioApplyImporterFacts(AssetDatabase& assets, const Uuid& id, const JsonValue& facts)
    {
        if (facts.isNull()) { return false; }

        const AssetRecord* record = assets.find(id);
        if (record == nullptr) { return false; }

        return Detail::writeFactsIfChanged(assets, *record, facts);
    }

    bool applyImporterFacts(AssetDatabase& assets, const Uuid& id)
    {
        return applyImporterFacts(assets, id, getBuiltinAssetImporters());
    }

    bool applyImporterFacts(AssetDatabase& assets, const Uuid& id,
                            const StudioImporterRegistry& importers)
    {
        const AssetRecord* record = assets.find(id);
        if (record == nullptr) { return false; }

        // One lookup where there was a chain of type comparisons. An asset whose type nothing
        // claims is left alone rather than treated as a failure: a project holds files Studio does
        // not import, and a scan that reported each of them as a problem would be a scan nobody
        // reads (`plan.md` STUDIO-10002).
        const StudioAssetImporter* importer = importers.forType(record->type);
        if (importer == nullptr) { return false; }

        // Read, then compared, then written -- in that order and in this one place. The gather is
        // the half that reads a file and is therefore the half `StudioImportQueue` can move to a
        // worker (`plan.md` STUDIO-10011); everything after it needs the database and stays on the
        // main thread. Copying the record's path and settings out first also survives the sidecar
        // write reallocating the record store underneath.
        const std::string absolutePath = assets.resolvePath(record->sourcePath);
        const StudioImportedFacts gathered =
            importer->gatherFacts(absolutePath, record->importerSettings);
        if (!gathered.succeeded()) { return false; }

        return Detail::writeFactsIfChanged(assets, *record, gathered.facts);
    }

    std::size_t applyImporterFacts(AssetDatabase& assets)
    {
        return applyImporterFacts(assets, getBuiltinAssetImporters());
    }

    std::size_t applyImporterFacts(AssetDatabase& assets, const StudioImporterRegistry& importers)
    {
        std::size_t changed = 0;

        // Ids first, because applying a fact writes a sidecar and may reallocate the record store
        // underneath a walk that is holding pointers into it.
        std::vector<Uuid> ids;
        ids.reserve(assets.getCount());
        for (const AssetRecord* record : assets.getAll()) { ids.push_back(record->id); }

        for (const Uuid& assetId : ids)
        {
            changed += applyImporterFacts(assets, assetId, importers) ? 1u : 0u;
        }
        return changed;
    }

    StudioImportedFacts Detail::gatherTextureFacts(const std::string& absolutePath, const JsonValue&)
    {
        std::string problem;
        const std::optional<ImageDescription> description =
            readImageDescription(absolutePath, &problem);
        if (!description) { return StudioImportedFacts{JsonValue{}, std::move(problem)}; }

        JsonValue facts = JsonValue::makeObject();
        facts.set("pixelSize", PropertyValue{StudioVector2{static_cast<float>(description->width),
                                                           static_cast<float>(description->height)}}
                                   .toJson());
        facts.set("sourceFormat", JsonValue{description->format});
        facts.set("sourceAlpha", JsonValue{description->hasAlphaChannel});
        return StudioImportedFacts{std::move(facts), {}};
    }

    void registerBuiltinImporters(ComponentRegistry& registry)
    {
        registry.registerComponent(makeTextureImporter());
        registry.registerComponent(makeSpriteFontImporter());
        registry.registerComponent(makeFontImporter());
        registry.registerComponent(makeSoundEffectImporter());
        registry.registerComponent(makeSongImporter());
        registry.registerComponent(makeModelImporter());
    }
}
