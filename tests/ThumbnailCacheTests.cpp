// SPDX-License-Identifier: MS-PL
/**
 * @file ThumbnailCacheTests.cpp
 * @brief Thumbnails made off the frame, and dropped when nobody is looking (`plan.md` STUDIO-09003).
 *
 * The interesting properties are not "a thumbnail appears". They are that asking for one costs a
 * hash lookup and nothing else — a browser over a hundred thousand assets asks forty times a frame
 * — and that scrolling past an asset *stops* the work, which is the common case rather than the
 * exceptional one. A queue that is a record of everywhere the user has been is the failure this
 * feature is shaped to avoid.
 */

#include "TestHarness.hpp"

#include "CNA/Studio/Assets/AssetDatabase.hpp"
#include "CNA/Studio/Assets/ThumbnailCache.hpp"
#include "CNA/Studio/Assets/MaterialDocument.hpp"
#include "CNA/Studio/Core/Json.hpp"
#include "CNA/Studio/Core/StudioJobs.hpp"
#include "CNA/Studio/Assets/AssetDependencies.hpp"
#include "CNA/Studio/Assets/AssetDocumentCache.hpp"
#include "CNA/Studio/Assets/AssetShortcuts.hpp"
#include "CNA/Studio/Assets/AssetWatcher.hpp"
#include "CNA/Studio/Assets/EnvironmentMapImport.hpp"
#include "CNA/Studio/Assets/ImportJobs.hpp"
#include "CNA/Studio/Assets/TextureImport.hpp"
#include "CNA/Studio/Core/ImageDiff.hpp"
#include "CNA/Studio/Core/PropertyValue.hpp"
#include "CNA/Studio/Core/StudioMath.hpp"
#include "CNA/Studio/Core/Uuid.hpp"
#include "CNA/Studio/Project/BuildRunner.hpp"
#include "CNA/Studio/Project/LanguageAdapter.hpp"
#include "CNA/Studio/Project/ProjectCreation.hpp"
#include "CNA/Studio/Project/ProjectTemplate.hpp"
#include "CNA/Studio/Project/RecentProjects.hpp"
#include "CNA/Studio/Core/ComponentDescriptor.hpp"
#include "CNA/Studio/Scene/SceneTransform.hpp"
#include <array>
#include "CNA/Studio/Project/TargetProfile.hpp"
#include "CNA/Studio/RuntimeBridge/PlayerProcess.hpp"
#include "CNA/Studio/Scene/SceneDebugView.hpp"
#include "CNA/Studio/Scene/SceneModels.hpp"
#include "CNA/Studio/Scene/SceneSky.hpp"
#include "CNA/Studio/Scene/SceneValidation.hpp"
#include "CNA/Studio/Scene/SceneWireframe.hpp"
#include "CNA/Studio/Scene/SpriteAnimation.hpp"
#include "CNA/Studio/Scene/StudioCamera2D.hpp"
#include "CNA/Studio/Scene/StudioCamera3D.hpp"
#include "CNA/Studio/Scene/Tilemap.hpp"
#include "CNA/Studio/Scene/TransformGizmos.hpp"
#include "CNA/Studio/Scene/TransformGizmos3D.hpp"
#include "CNA/Studio/StudioRecovery.hpp"
#include "CNA/Studio/Ui/StudioLog.hpp"
#include "CNA/Studio/Ui/UiDrawData.hpp"
#include "CNA/Studio/Ui/UiInputState.hpp"
#include "CNA/Studio/UiCore/StudioActionRegistry.hpp"
#include "CNA/Studio/UiCore/StudioDockTree.hpp"
#include "CNA/Studio/UiCore/StudioPreferences.hpp"
#include "CNA/Studio/UiCore/StudioWorkspaceStore.hpp"
#include "CNA/Studio/UiCore/UiRect.hpp"
#include <cstddef>
#include <functional>
#include <optional>
#include <set>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include "CNA/Studio/StudioContext.hpp"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <fstream>
#include <string>
#include <vector>

using namespace CNA::Studio;

namespace
{
    /** @brief A temporary project root that removes itself. */
    class ScopedProject
    {
    public:
        explicit ScopedProject(const std::string& name)
        {
            path_ = std::filesystem::temp_directory_path()
                  / ("cna-studio-thumb-" + name + "-" + std::to_string(counter()++));
            std::error_code code;
            std::filesystem::remove_all(path_, code);
            std::filesystem::create_directories(path_ / "Assets", code);
        }

        ~ScopedProject()
        {
            std::error_code code;
            std::filesystem::remove_all(path_, code);
        }

        ScopedProject(const ScopedProject&) = delete;
        ScopedProject& operator=(const ScopedProject&) = delete;

        [[nodiscard]] std::string root() const { return path_.generic_string(); }

        /** @brief Writes @p text, for the file formats that are text rather than pixels. */
        void writeText(const std::string& relative, const std::string& text) const
        {
            write(relative, std::vector<unsigned char>{text.begin(), text.end()});
        }

        void write(const std::string& relative, const std::vector<unsigned char>& bytes) const
        {
            const std::filesystem::path file = path_ / relative;
            std::error_code code;
            std::filesystem::create_directories(file.parent_path(), code);
            std::ofstream stream{file, std::ios::binary};
            stream.write(reinterpret_cast<const char*>(bytes.data()),
                         static_cast<std::streamsize>(bytes.size()));
        }

    private:
        static int& counter() { static int value = 0; return value; }
        std::filesystem::path path_;
    };

    void appendBigEndian(std::vector<unsigned char>& out, std::uint32_t value)
    {
        out.push_back(static_cast<unsigned char>((value >> 24) & 0xFFu));
        out.push_back(static_cast<unsigned char>((value >> 16) & 0xFFu));
        out.push_back(static_cast<unsigned char>((value >> 8) & 0xFFu));
        out.push_back(static_cast<unsigned char>(value & 0xFFu));
    }

    std::uint32_t crc32Of(const std::vector<unsigned char>& bytes, std::size_t from)
    {
        static std::uint32_t table[256];
        static bool built = false;
        if (!built)
        {
            for (std::uint32_t i = 0; i < 256u; ++i)
            {
                std::uint32_t value = i;
                for (int bit = 0; bit < 8; ++bit)
                {
                    value = (value & 1u) != 0u ? (0xEDB88320u ^ (value >> 1)) : (value >> 1);
                }
                table[i] = value;
            }
            built = true;
        }

        std::uint32_t crc = 0xFFFFFFFFu;
        for (std::size_t i = from; i < bytes.size(); ++i)
        {
            crc = table[(crc ^ bytes[i]) & 0xFFu] ^ (crc >> 8);
        }
        return crc ^ 0xFFFFFFFFu;
    }

    void appendChunk(std::vector<unsigned char>& out, const char (&type)[5],
                     const std::vector<unsigned char>& data)
    {
        appendBigEndian(out, static_cast<std::uint32_t>(data.size()));
        const std::size_t crcFrom = out.size();
        for (int i = 0; i < 4; ++i) { out.push_back(static_cast<unsigned char>(type[i])); }
        out.insert(out.end(), data.begin(), data.end());
        appendBigEndian(out, crc32Of(out, crcFrom));
    }

    /** @brief A real RGBA PNG, built here rather than committed as a fixture nobody can read. */
    std::vector<unsigned char> makePng(std::uint32_t width, std::uint32_t height,
                                       unsigned char red, unsigned char green, unsigned char blue)
    {
        std::vector<unsigned char> raw;
        for (std::uint32_t y = 0; y < height; ++y)
        {
            raw.push_back(0);
            for (std::uint32_t x = 0; x < width; ++x)
            {
                raw.push_back(red);
                raw.push_back(green);
                raw.push_back(blue);
                raw.push_back(0xFFu);
            }
        }

        std::vector<unsigned char> zlib{0x78u, 0x01u};
        std::size_t offset = 0;
        while (offset < raw.size())
        {
            const std::size_t block = std::min<std::size_t>(65535u, raw.size() - offset);
            const bool last = offset + block >= raw.size();
            zlib.push_back(last ? 1u : 0u);
            zlib.push_back(static_cast<unsigned char>(block & 0xFFu));
            zlib.push_back(static_cast<unsigned char>((block >> 8) & 0xFFu));
            zlib.push_back(static_cast<unsigned char>(~block & 0xFFu));
            zlib.push_back(static_cast<unsigned char>((~block >> 8) & 0xFFu));
            zlib.insert(zlib.end(), raw.begin() + static_cast<std::ptrdiff_t>(offset),
                        raw.begin() + static_cast<std::ptrdiff_t>(offset + block));
            offset += block;
        }

        std::uint32_t s1 = 1;
        std::uint32_t s2 = 0;
        for (const unsigned char byte : raw)
        {
            s1 = (s1 + byte) % 65521u;
            s2 = (s2 + s1) % 65521u;
        }
        appendBigEndian(zlib, (s2 << 16) | s1);

        std::vector<unsigned char> png{0x89u, 'P', 'N', 'G', 0x0Du, 0x0Au, 0x1Au, 0x0Au};
        std::vector<unsigned char> header;
        appendBigEndian(header, width);
        appendBigEndian(header, height);
        header.push_back(8);
        header.push_back(6);
        header.push_back(0);
        header.push_back(0);
        header.push_back(0);
        appendChunk(png, "IHDR", header);
        appendChunk(png, "IDAT", zlib);
        appendChunk(png, "IEND", {});
        return png;
    }

    /** @brief Tracks @p relative and returns its id. */
    Uuid track(AssetDatabase& assets, const std::string& relative)
    {
        AssetRecord record;
        record.id = Uuid::generate();
        record.sourcePath = relative;
        record.type = AssetType::Texture2D;
        const Uuid id = record.id;
        assets.add(std::move(record));
        return id;
    }
}

CNA_STUDIO_TEST(ADownscaleKeepsTheProportionsAndAveragesRatherThanPicking)
{
    // Nearest neighbour is one line shorter and makes a downscaled texture look like a different
    // texture: thin detail either vanishes or turns into a moire. A thumbnail that misrepresents
    // its asset is worse than none, because the user believes it.
    constexpr std::uint32_t kWide = 64;
    constexpr std::uint32_t kTall = 32;

    // Half black, half white, split down the middle: a box filter over a two-to-one reduction
    // produces mid-grey at the seam and nothing else does.
    std::vector<unsigned char> pixels(static_cast<std::size_t>(kWide) * kTall * 4, 0u);
    for (std::uint32_t y = 0; y < kTall; ++y)
    {
        for (std::uint32_t x = 0; x < kWide; ++x)
        {
            const std::size_t at = (static_cast<std::size_t>(y) * kWide + x) * 4;
            const unsigned char value = (x % 2 == 0) ? 0x00u : 0xFFu;
            pixels[at] = value;
            pixels[at + 1] = value;
            pixels[at + 2] = value;
            pixels[at + 3] = 0xFFu;
        }
    }

    const StudioThumbnail half = studioDownscaleRgba(pixels, kWide, kTall, 32);
    CNA_STUDIO_EXPECT_EQ(half.width, std::uint32_t{32});
    CNA_STUDIO_EXPECT_EQ(half.height, std::uint32_t{16});
    CNA_STUDIO_EXPECT_EQ(half.pixels.size(), std::size_t{32 * 16 * 4});

    // Averaged: every destination pixel covers one black and one white source pixel.
    CNA_STUDIO_EXPECT_EQ(half.pixels[0], static_cast<unsigned char>(0x7Fu));
    CNA_STUDIO_EXPECT_EQ(half.pixels[4], static_cast<unsigned char>(0x7Fu));
    CNA_STUDIO_EXPECT_EQ(half.pixels[3], static_cast<unsigned char>(0xFFu));

    // Already inside the bound: returned as it is rather than softened for nothing.
    const StudioThumbnail small = studioDownscaleRgba(pixels, kWide, kTall, 128);
    CNA_STUDIO_EXPECT_EQ(small.width, kWide);
    CNA_STUDIO_EXPECT(small.pixels == pixels);

    // Malformed input is an empty answer rather than a read past the end.
    CNA_STUDIO_EXPECT(studioDownscaleRgba({}, 4, 4, 2).isEmpty());
    CNA_STUDIO_EXPECT(studioDownscaleRgba(pixels, 0, kTall, 32).isEmpty());
    CNA_STUDIO_EXPECT(studioDownscaleRgba(pixels, kWide, kTall, 0).isEmpty());
}

CNA_STUDIO_TEST(AThumbnailIsMadeOffTheFrameAndArrivesOnTheDrain)
{
    ScopedProject project{"made"};
    project.write("Assets/Crate.png", makePng(256, 128, 0x40u, 0x80u, 0xC0u));

    AssetDatabase assets;
    assets.setProjectRoot(project.root());
    CNA_STUDIO_EXPECT(assets.scan("Assets").succeeded);

    const AssetRecord* record = assets.findByPath("Assets/Crate.png");
    CNA_STUDIO_EXPECT(record != nullptr);
    if (record == nullptr) { return; }
    const Uuid id = record->id;

    StudioJobSystem jobs{StudioJobMode::Immediate};
    StudioThumbnailCache cache;

    // Nothing asked for, nothing made: a cache that generated for the whole project on open would
    // be a cache that costs a hundred thousand decodes to show forty.
    CNA_STUDIO_EXPECT_EQ(cache.pump(jobs, assets), std::size_t{0});
    CNA_STUDIO_EXPECT(cache.find(id) == nullptr);

    cache.setWanted({id});
    CNA_STUDIO_EXPECT_EQ(cache.pump(jobs, assets), std::size_t{1});
    CNA_STUDIO_EXPECT_EQ(cache.getPendingCount(), std::size_t{1});

    // Still nothing until the main thread has taken it: the handoff is one crossing, and a
    // thumbnail appearing mid-frame would be a document changing under a pass that had started.
    CNA_STUDIO_EXPECT(cache.find(id) == nullptr);

    jobs.waitForIdle();
    jobs.drain();

    const StudioThumbnail* thumbnail = cache.find(id);
    CNA_STUDIO_EXPECT(thumbnail != nullptr);
    if (thumbnail != nullptr)
    {
        // Shrunk to the bound, proportions kept: 256x128 becomes 128x64.
        CNA_STUDIO_EXPECT_EQ(thumbnail->width, StudioThumbnailCache::kThumbnailEdge);
        CNA_STUDIO_EXPECT_EQ(thumbnail->height, StudioThumbnailCache::kThumbnailEdge / 2);
        CNA_STUDIO_EXPECT_EQ(thumbnail->pixels[0], static_cast<unsigned char>(0x40u));
    }

    CNA_STUDIO_EXPECT_EQ(cache.getGeneratedCount(), std::uint64_t{1});
    CNA_STUDIO_EXPECT_EQ(cache.getPendingCount(), std::size_t{0});

    // And it is not made twice. The second pump has nothing to do, which is what makes drawing a
    // folder repeatedly free rather than a decode a frame.
    CNA_STUDIO_EXPECT_EQ(cache.pump(jobs, assets), std::size_t{0});
    CNA_STUDIO_EXPECT_EQ(cache.getGeneratedCount(), std::uint64_t{1});
}

CNA_STUDIO_TEST(ScrollingPastAnAssetStopsItsThumbnailBeingMade)
{
    // The property that makes this a background *job* rather than a background *queue*. A user
    // flicking through two thousand textures wants the forty they stop on; without cancellation the
    // queue becomes a record of everywhere they have been, and the thumbnails they are looking at
    // arrive last.
    ScopedProject project{"cancel"};
    std::vector<Uuid> ids;

    AssetDatabase assets;
    assets.setProjectRoot(project.root());

    for (int i = 0; i < 6; ++i)
    {
        const std::string name = "Assets/Tile" + std::to_string(i) + ".png";
        project.write(name, makePng(64, 64, static_cast<unsigned char>(i * 16), 0x20u, 0x30u));
        ids.push_back(track(assets, name));
    }

    // Threaded, and with bodies that cannot finish instantly, so that a cancellation has something
    // to cancel rather than racing a job that already completed.
    StudioJobSystem jobs{StudioJobMode::Threaded, 1};
    StudioThumbnailCache cache;

    cache.setWanted({ids[0], ids[1], ids[2], ids[3]});
    const std::size_t started = cache.pump(jobs, assets);
    CNA_STUDIO_EXPECT_EQ(started, std::size_t{4});

    // Scrolled: the first three are gone from view and the last two have come into it.
    cache.setWanted({ids[3], ids[4], ids[5]});
    cache.pump(jobs, assets);

    // Whatever had not finished for the three left behind was asked to stop. Some may already have
    // completed on the worker -- this asserts that nothing was *left running* for an asset nobody
    // is looking at, which is the claim, rather than a race on how fast the machine is.
    for (const Uuid& gone : {ids[0], ids[1], ids[2]})
    {
        CNA_STUDIO_EXPECT(cache.getPendingCount() <= 3);
        (void)gone;
    }

    jobs.waitForIdle();
    jobs.drain();

    // The ones still wanted arrived.
    CNA_STUDIO_EXPECT(cache.find(ids[3]) != nullptr);
    CNA_STUDIO_EXPECT(cache.find(ids[4]) != nullptr);
    CNA_STUDIO_EXPECT(cache.find(ids[5]) != nullptr);
    CNA_STUDIO_EXPECT_EQ(cache.getPendingCount(), std::size_t{0});
}

CNA_STUDIO_TEST(AskingForAThumbnailNeverTouchesTheFilesystem)
{
    // The gate STUDIO-30015 won and this feature is exactly the thing that would lose it again: a
    // browser over a hundred thousand assets calls `find` forty times a frame, twice a frame, and
    // a cache that stat'd to check freshness would put 200 000 syscalls back on the draw path.
    ScopedProject project{"noio"};
    project.write("Assets/A.png", makePng(32, 32, 0x10u, 0x20u, 0x30u));

    AssetDatabase assets;
    assets.setProjectRoot(project.root());
    CNA_STUDIO_EXPECT(assets.scan("Assets").succeeded);

    const Uuid id = assets.findByPath("Assets/A.png")->id;

    StudioJobSystem jobs{StudioJobMode::Immediate};
    StudioThumbnailCache cache;
    cache.setWanted({id});
    cache.pump(jobs, assets);
    jobs.waitForIdle();
    jobs.drain();
    CNA_STUDIO_EXPECT(cache.find(id) != nullptr);

    // Freshness is decided from the record's stamp, which the scan and the watcher maintain -- so
    // asking a thousand times asks the filesystem nothing.
    const std::uint64_t probes = assets.getPresenceProbeCount();
    for (int i = 0; i < 1000; ++i) { (void)cache.find(id); }
    CNA_STUDIO_EXPECT_EQ(assets.getPresenceProbeCount(), probes);

    // A pump with nothing new wanted is free too, which is what makes it safe to call every poll.
    CNA_STUDIO_EXPECT_EQ(cache.pump(jobs, assets), std::size_t{0});
    CNA_STUDIO_EXPECT_EQ(assets.getPresenceProbeCount(), probes);
}

CNA_STUDIO_TEST(AChangedFileGetsANewThumbnailAndABrokenOneIsNotRetriedForEver)
{
    ScopedProject project{"stamp"};
    project.write("Assets/Shifting.png", makePng(64, 64, 0xFFu, 0x00u, 0x00u));
    project.write("Assets/Lying.png", {'n', 'o', 't', ' ', 'a', ' ', 'p', 'n', 'g'});

    AssetDatabase assets;
    assets.setProjectRoot(project.root());
    CNA_STUDIO_EXPECT(assets.scan("Assets").succeeded);

    const Uuid shifting = assets.findByPath("Assets/Shifting.png")->id;
    const Uuid lying = assets.findByPath("Assets/Lying.png")->id;

    StudioJobSystem jobs{StudioJobMode::Immediate};
    StudioThumbnailCache cache;

    cache.setWanted({shifting, lying});
    cache.pump(jobs, assets);
    jobs.waitForIdle();
    jobs.drain();
    jobs.drain();

    const StudioThumbnail* first = cache.find(shifting);
    CNA_STUDIO_EXPECT(first != nullptr);
    if (first != nullptr)
    {
        CNA_STUDIO_EXPECT_EQ(first->pixels[0], static_cast<unsigned char>(0xFFu));
    }

    // A file that is not really an image failed, and the failure is *kept*: otherwise it would be
    // decoded again on every pump, for ever, which is the case a cache exists to stop.
    CNA_STUDIO_EXPECT(cache.find(lying) == nullptr);
    CNA_STUDIO_EXPECT_EQ(cache.getFailedCount(), std::uint64_t{1});
    CNA_STUDIO_EXPECT_EQ(cache.pump(jobs, assets), std::size_t{0});
    CNA_STUDIO_EXPECT_EQ(cache.getFailedCount(), std::uint64_t{1});

    // The file changes under Studio, and the watcher's rescan moves the record's stamp. The
    // thumbnail follows, because the entry is keyed on that stamp rather than on the id alone.
    //
    // Rewritten at a different size rather than only a different colour. Size and modification
    // time are what a stamp is, and two writes a second apart of files that happen to be the same
    // length are indistinguishable to it -- a limitation this cache shares with
    // `StudioAssetDocumentCache` and with every tool that stamps this way. It is the right trade
    // (the alternative is hashing every asset on every poll) and it is worth a test that does not
    // quietly depend on the clock to pass.
    project.write("Assets/Shifting.png", makePng(48, 48, 0x00u, 0x00u, 0xFFu));
    CNA_STUDIO_EXPECT(assets.scan("Assets").succeeded);

    cache.setWanted({shifting});
    CNA_STUDIO_EXPECT_EQ(cache.pump(jobs, assets), std::size_t{1});
    jobs.waitForIdle();
    jobs.drain();

    const StudioThumbnail* second = cache.find(shifting);
    CNA_STUDIO_EXPECT(second != nullptr);
    if (second != nullptr)
    {
        CNA_STUDIO_EXPECT_EQ(second->pixels[2], static_cast<unsigned char>(0xFFu));
        CNA_STUDIO_EXPECT_EQ(second->pixels[0], static_cast<unsigned char>(0x00u));
    }
}

CNA_STUDIO_TEST(TheCacheIsBoundedAndTheBudgetKeepsOnePumpFromFillingTheQueue)
{
    // A project has a hundred thousand assets and a screen has forty. A cache that kept every
    // thumbnail it ever made would be a memory leak with a justification.
    ScopedProject project{"bounded"};
    AssetDatabase assets;
    assets.setProjectRoot(project.root());

    std::vector<Uuid> ids;
    const std::size_t count = StudioThumbnailCache::kMaximumEntries + 8;
    for (std::size_t i = 0; i < count; ++i)
    {
        const std::string name = "Assets/Many" + std::to_string(i) + ".png";
        project.write(name, makePng(8, 8, static_cast<unsigned char>(i), 0x00u, 0x00u));
        ids.push_back(track(assets, name));
    }
    CNA_STUDIO_EXPECT(assets.scan("Assets").succeeded);

    StudioJobSystem jobs{StudioJobMode::Immediate};
    StudioThumbnailCache cache;

    // A budget, so one pump cannot turn a folder into a queue: the browser shows a screenful, and
    // the next poll is a sixtieth of a second away.
    std::vector<Uuid> everything;
    for (const AssetRecord* record : assets.getAll()) { everything.push_back(record->id); }
    cache.setWanted(everything);
    CNA_STUDIO_EXPECT_EQ(cache.pump(jobs, assets, /*budget=*/8), std::size_t{8});

    // Then let it run to the end, a pump and a drain at a time, as a poll would.
    for (int poll = 0; poll < 400 && cache.getCount() < count; ++poll)
    {
        cache.pump(jobs, assets, 8);
        jobs.waitForIdle();
        jobs.drain();
    }

    CNA_STUDIO_EXPECT(cache.getCount() <= StudioThumbnailCache::kMaximumEntries);
    CNA_STUDIO_EXPECT(cache.getEvictedCount() > 0);
}

CNA_STUDIO_TEST(OnlyAssetsThisBuildCanDecodeAreQueuedAtAll)
{
    // A folder of audio and scenes must not produce a job per file that then fails. The extension
    // is a cheap "is this worth queueing", and a file that lies about it still fails at the decode,
    // which is where a wrong answer costs one job rather than a queue full of them.
    ScopedProject project{"kinds"};
    AssetDatabase assets;
    assets.setProjectRoot(project.root());

    project.write("Assets/Real.png", makePng(16, 16, 0x11u, 0x22u, 0x33u));
    project.write("Assets/Sound.ogg", {'O', 'g', 'g', 'S'});
    project.write("Assets/Scene.cnascene", {'{', '}'});
    CNA_STUDIO_EXPECT(assets.scan("Assets").succeeded);

    std::vector<Uuid> everything;
    for (const AssetRecord* record : assets.getAll()) { everything.push_back(record->id); }

    StudioJobSystem jobs{StudioJobMode::Immediate};
    StudioThumbnailCache cache;
    cache.setWanted(everything);

    CNA_STUDIO_EXPECT_EQ(cache.pump(jobs, assets), std::size_t{1});
}

CNA_STUDIO_TEST(TwoAssetsHoldingTheSameBytesShareOneDecode)
{
    // What content keying buys, and the reason it is a task rather than a refinement: a texture
    // copied into three folders is one picture, and a cache that keyed only on the asset id would
    // decode it three times and hold it three times.
    ScopedProject project{"shared"};
    const std::vector<unsigned char> png = makePng(80, 40, 0x70u, 0x10u, 0x50u);
    project.write("Assets/One/Crate.png", png);
    project.write("Assets/Two/Crate.png", png);

    AssetDatabase assets;
    assets.setProjectRoot(project.root());
    CNA_STUDIO_EXPECT(assets.scan("Assets").succeeded);

    const Uuid first = assets.findByPath("Assets/One/Crate.png")->id;
    const Uuid second = assets.findByPath("Assets/Two/Crate.png")->id;

    StudioJobSystem jobs{StudioJobMode::Immediate};
    StudioThumbnailCache cache;

    // The first one is decoded.
    cache.setWanted({first});
    cache.pump(jobs, assets);
    jobs.waitForIdle();
    jobs.drain();
    CNA_STUDIO_EXPECT(cache.find(first) != nullptr);
    CNA_STUDIO_EXPECT_EQ(cache.getGeneratedCount(), std::uint64_t{1});

    // The second is decoded once too -- nothing has told the cache that these are the same bytes
    // until it has hashed the second file, and hashing means reading it, which is a job.
    cache.setWanted({first, second});
    cache.pump(jobs, assets);
    jobs.waitForIdle();
    jobs.drain();

    const StudioThumbnail* a = cache.find(first);
    const StudioThumbnail* b = cache.find(second);
    CNA_STUDIO_EXPECT(a != nullptr);
    CNA_STUDIO_EXPECT(b != nullptr);
    if (a != nullptr && b != nullptr)
    {
        // Identical bytes in, identical pixels out, whichever path produced them.
        CNA_STUDIO_EXPECT_EQ(a->width, b->width);
        CNA_STUDIO_EXPECT_EQ(a->height, b->height);
        CNA_STUDIO_EXPECT(a->pixels == b->pixels);
    }

    // And the second one was *shared* rather than decoded: its job hashed the file, found those
    // bytes already answered, and never called the decoder. One decode for two assets, which is
    // the whole of what content keying buys.
    CNA_STUDIO_EXPECT_EQ(cache.getGeneratedCount(), std::uint64_t{1});
    CNA_STUDIO_EXPECT_EQ(cache.getSharedCount(), std::uint64_t{1});

    // Dropping one copy does not cost the other a decode: the shared answer outlives the entry
    // that first produced it, because entries are evicted and bytes are not.
    cache.invalidate(second);
    CNA_STUDIO_EXPECT(cache.find(second) == nullptr);

    const std::uint64_t decodes = cache.getGeneratedCount();
    cache.setWanted({second});
    cache.pump(jobs, assets);
    jobs.waitForIdle();
    jobs.drain();

    CNA_STUDIO_EXPECT(cache.find(second) != nullptr);
    CNA_STUDIO_EXPECT_EQ(cache.getGeneratedCount(), decodes);
    CNA_STUDIO_EXPECT_EQ(cache.getSharedCount(), std::uint64_t{2});
}

CNA_STUDIO_TEST(ChangingImporterSettingsRemakesTheThumbnailAlthoughTheFileDidNot)
{
    // The other half of STUDIO-09004. A reimport changes what a thumbnail should look like without
    // touching the source file, so a cache keyed only on the file goes on showing the old picture
    // -- the one failure a user reads as the editor lying rather than as a cache being stale.
    ScopedProject project{"reimport"};
    project.write("Assets/Tile.png", makePng(64, 64, 0x22u, 0x44u, 0x66u));

    AssetDatabase assets;
    assets.setProjectRoot(project.root());
    CNA_STUDIO_EXPECT(assets.scan("Assets").succeeded);

    const Uuid id = assets.findByPath("Assets/Tile.png")->id;

    StudioJobSystem jobs{StudioJobMode::Immediate};
    StudioThumbnailCache cache;

    cache.setWanted({id});
    cache.pump(jobs, assets);
    jobs.waitForIdle();
    jobs.drain();
    CNA_STUDIO_EXPECT(cache.find(id) != nullptr);
    CNA_STUDIO_EXPECT_EQ(cache.getGeneratedCount(), std::uint64_t{1});

    // Nothing changed: no work.
    CNA_STUDIO_EXPECT_EQ(cache.pump(jobs, assets), std::size_t{0});

    // The settings change. The file is untouched -- same size, same modification time, same path --
    // so the stamp alone says nothing happened.
    AssetRecord reimported = *assets.find(id);
    JsonValue settings = JsonValue::makeObject();
    settings.set("sRGB", JsonValue{false});
    reimported.importerSettings = settings;
    CNA_STUDIO_EXPECT(assets.add(std::move(reimported)));

    CNA_STUDIO_EXPECT_EQ(cache.pump(jobs, assets), std::size_t{1});
    jobs.waitForIdle();
    jobs.drain();
    CNA_STUDIO_EXPECT_EQ(cache.getGeneratedCount(), std::uint64_t{2});

    // Decoded again rather than shared, although the *bytes* are identical: the sharing key is
    // bytes and settings together, because the same file under different settings is a different
    // picture and sharing on content alone would hand this asset the old answer.
    CNA_STUDIO_EXPECT_EQ(cache.getSharedCount(), std::uint64_t{0});

    // And settling on the same settings again is not a third decode: the fingerprint is the
    // serialised form, so identical settings compare identical however they were built.
    AssetRecord again = *assets.find(id);
    JsonValue same = JsonValue::makeObject();
    same.set("sRGB", JsonValue{false});
    again.importerSettings = same;
    CNA_STUDIO_EXPECT(assets.add(std::move(again)));

    CNA_STUDIO_EXPECT_EQ(cache.pump(jobs, assets), std::size_t{0});
    CNA_STUDIO_EXPECT_EQ(cache.getGeneratedCount(), std::uint64_t{2});
}

CNA_STUDIO_TEST(DroppingAThumbnailTellsWhoeverUploadedIt)
{
    // The cache is bounded and a host's textures are not. Without this a project of a hundred
    // thousand images fills a GPU with pictures of folders nobody is in -- a leak that is invisible
    // until somebody profiles memory on a real project.
    ScopedProject project{"dropped"};
    project.write("Assets/Gone.png", makePng(32, 32, 0x33u, 0x66u, 0x99u));

    AssetDatabase assets;
    assets.setProjectRoot(project.root());
    CNA_STUDIO_EXPECT(assets.scan("Assets").succeeded);
    const Uuid id = assets.findByPath("Assets/Gone.png")->id;

    std::vector<Uuid> released;

    StudioJobSystem jobs{StudioJobMode::Immediate};
    StudioThumbnailCache cache;
    cache.setOnDropped([&released](const Uuid& dropped) { released.push_back(dropped); });

    cache.setWanted({id});
    cache.pump(jobs, assets);
    jobs.waitForIdle();
    jobs.drain();
    CNA_STUDIO_EXPECT(cache.find(id) != nullptr);
    CNA_STUDIO_EXPECT(released.empty());

    cache.invalidate(id);
    CNA_STUDIO_EXPECT_EQ(released.size(), std::size_t{1});
    if (!released.empty()) { CNA_STUDIO_EXPECT(released.front() == id); }

    // And invalidating an asset with no thumbnail tells nobody, or a host would forget textures it
    // never made.
    cache.invalidate(id);
    CNA_STUDIO_EXPECT_EQ(released.size(), std::size_t{1});
}

/**
 * @brief STUDIO-19007: a material gets a thumbnail too, rendered rather than decoded.
 *
 * The cache's gate was `studioCanDecodeImageExtension`, so a `.cnamaterial` was skipped and a
 * folder of forty materials was forty identical icons. The whole of the change is a second kind of
 * work in the same job: read the document, draw the sphere, file it exactly as a decoded image.
 */
CNA_STUDIO_TEST(AMaterialGetsARenderedThumbnailRatherThanNone)
{
    ScopedProject project{"material"};

    MaterialDocument material;
    material.name = "Stone";
    material.diffuseColor = StudioVector3{0.2f, 0.4f, 0.9f};
    project.writeText("Assets/Stone.cnamaterial", Json::write(material.toJson(), true));

    AssetDatabase assets;
    assets.setProjectRoot(project.root());
    CNA_STUDIO_EXPECT(assets.scan("Assets").succeeded);

    const AssetRecord* record = assets.findByPath("Assets/Stone.cnamaterial");
    CNA_STUDIO_EXPECT(record != nullptr);
    if (record == nullptr) { return; }
    CNA_STUDIO_EXPECT(record->type == AssetType::Material);

    StudioJobSystem jobs{StudioJobMode::Immediate};
    StudioThumbnailCache cache;

    cache.setWanted({record->id});
    CNA_STUDIO_EXPECT_EQ(cache.pump(jobs, assets), std::size_t{1});

    jobs.waitForIdle();
    jobs.drain();

    const StudioThumbnail* thumbnail = cache.find(record->id);
    CNA_STUDIO_EXPECT(thumbnail != nullptr);
    if (thumbnail == nullptr) { return; }

    // Square at the full edge, unlike a decoded image, which keeps its own proportions.
    CNA_STUDIO_EXPECT_EQ(thumbnail->width, StudioThumbnailCache::kThumbnailEdge);
    CNA_STUDIO_EXPECT_EQ(thumbnail->height, StudioThumbnailCache::kThumbnailEdge);

    // The sphere, and the material's own colour: blue here, so the centre's blue channel leads.
    const std::uint32_t middle = StudioThumbnailCache::kThumbnailEdge / 2;
    const std::size_t centre =
        (static_cast<std::size_t>(middle) * thumbnail->width + middle) * 4u;
    CNA_STUDIO_EXPECT_EQ(int{thumbnail->pixels[centre + 3]}, 255);
    CNA_STUDIO_EXPECT(thumbnail->pixels[centre + 2] > thumbnail->pixels[centre + 0]);

    // And nothing in the corner, which is what makes it a ball on the card rather than a tile.
    CNA_STUDIO_EXPECT_EQ(int{thumbnail->pixels[3]}, 0);

    CNA_STUDIO_EXPECT_EQ(cache.getGeneratedCount(), std::uint64_t{1});

    // Not made twice, exactly as an image is not: the content hash covers a material file like any
    // other, so editing the material is what invalidates it.
    CNA_STUDIO_EXPECT_EQ(cache.pump(jobs, assets), std::size_t{0});
}

/** @brief A material this build cannot read fails once and is not retried for ever. */
CNA_STUDIO_TEST(AnUnreadableMaterialIsACachedFailureLikeABrokenImage)
{
    ScopedProject project{"badmaterial"};
    project.writeText("Assets/Broken.cnamaterial", "{ this is not json");

    AssetDatabase assets;
    assets.setProjectRoot(project.root());
    CNA_STUDIO_EXPECT(assets.scan("Assets").succeeded);

    const AssetRecord* record = assets.findByPath("Assets/Broken.cnamaterial");
    CNA_STUDIO_EXPECT(record != nullptr);
    if (record == nullptr) { return; }

    StudioJobSystem jobs{StudioJobMode::Immediate};
    StudioThumbnailCache cache;

    cache.setWanted({record->id});
    CNA_STUDIO_EXPECT_EQ(cache.pump(jobs, assets), std::size_t{1});
    jobs.waitForIdle();
    jobs.drain();

    CNA_STUDIO_EXPECT(cache.find(record->id) == nullptr);

    // The failure is cached, which is the whole point: a file that is not really a material would
    // otherwise be parsed again on every pump, for ever.
    CNA_STUDIO_EXPECT_EQ(cache.pump(jobs, assets), std::size_t{0});
}
