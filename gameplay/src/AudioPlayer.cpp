// SPDX-License-Identifier: MS-PL
#include "CNA/Gameplay/AudioPlayer.hpp"

#include "CNA/Gameplay/CnaAccess.hpp"
#include "CNA/Studio/Assets/AssetDatabase.hpp"

#include "CnaEngine/Audio/SoundSystem.hpp"

#include <algorithm>
#include <exception>
#include <unordered_map>
#include <unordered_set>

namespace CNA::Gameplay
{
    namespace xna = Microsoft::Xna::Framework;

    struct AudioPlayer::Impl
    {
        struct Playing
        {
            CnaEngine::Audio::VoiceId voice = 0;
            std::uint32_t plays = 0;
            std::uint32_t stops = 0;
            bool seen = false;
            bool started = false;
            Uuid clip;
            bool loops = false;
        };
        /** @brief What plays on when the scene changes, until the next one has said whether it plays the same. */
        std::unordered_map<Uuid, CnaEngine::Audio::VoiceId> carried;

        const Studio::AssetDatabase& assets;
        // Declared before the voices that use them, so destroyed after.
        std::unordered_map<Uuid, std::unique_ptr<xna::Audio::SoundEffect>> clips;
        CnaEngine::Audio::SoundSystem sounds;
        std::unordered_map<const AudioSource*, Playing> sources;
        std::vector<std::string> problems;
        std::unordered_set<std::string> reported;
        CnaEngine::Audio::VoiceId heard = 0;

        explicit Impl(const Studio::AssetDatabase& database) : assets(database) {}

        void problem(std::string text)
        {
            if (reported.insert(text).second) { problems.push_back(std::move(text)); }
        }

        const xna::Audio::SoundEffect* clip(const Uuid& id)
        {
            if (!id.isValid()) { return nullptr; }
            if (const auto found = clips.find(id); found != clips.end()) { return found->second.get(); }
            std::unique_ptr<xna::Audio::SoundEffect>& slot = clips[id];
            const Studio::AssetRecord* asset = assets.find(id);
            if (asset == nullptr) { problem("sound " + id.toString() + " is not in the project"); return nullptr; }
            try { slot = std::make_unique<xna::Audio::SoundEffect>(assets.resolvePath(asset->sourcePath)); }
            catch (const std::exception& error) { problem("'" + asset->sourcePath + "': " + error.what()); }
            return slot.get();
        }

        /** @brief How loud a file is wherever it is played, from its import settings. */
        [[nodiscard]] float loudness(const Uuid& id) const
        {
            const Studio::AssetRecord* asset = assets.find(id);
            return asset != nullptr ? static_cast<float>(std::clamp(asset->importerSettings["importVolume"].asNumber(1.0), 0.0, 1.0)) : 1.0f;
        }

        void start(AudioSource& source, Playing& playing, const World& world)
        {
            const xna::Audio::SoundEffect* sound = clip(source.clip.id);
            if (sound == nullptr) { return; }
            CnaEngine::Audio::VoiceOptions options;
            options.volume = std::clamp(source.volume, 0.0f, 1.0f) * loudness(source.clip.id);
            options.pitch = std::clamp(source.pitch, -1.0f, 1.0f);
            options.pan = std::clamp(source.pan, -1.0f, 1.0f);
            options.loop = source.loop;
            options.category = source.group;
            if (source.is3D) { options.position = toXna(toRender(world, source.entity().transform().worldPosition())); }
            playing.clip = source.clip.id;
            playing.loops = source.loop && !source.is3D;
            if (const auto same = carried.find(source.clip.id); same != carried.end() && source.loop && !source.is3D)
            {
                playing.voice = same->second;
                carried.erase(same);
                return;
            }
            playing.voice = sounds.Play(*sound, options);
        }
    };

    AudioPlayer::AudioPlayer(const Studio::AssetDatabase& assets) : impl_(std::make_unique<Impl>(assets)) {}
    AudioPlayer::~AudioPlayer() = default;

    void AudioPlayer::update(const World& world, const ViewCamera& camera, float seconds)
    {
        Impl& self = *impl_;
        // Heard from the first listener, or from the camera of a scene without one.
        CnaEngine::Audio::Listener listener;
        const Entity* ears = nullptr;
        world.each<AudioListener>([&](AudioListener& found) { if (ears == nullptr) { ears = &found.entity(); } });
        if (ears == nullptr) { ears = camera.entity; }
        if (ears != nullptr)
        {
            listener.position = toXna(toRender(world, ears->transform().worldPosition()));
            listener.forward = toXna(toRender(world, ears->transform().forward()));
            listener.up = toXna(toRender(world, ears->transform().up()));
        }
        self.sounds.SetListener(listener);

        // The player's volumes, by the groups in use.
        const Progress& settings = world.settings();
        self.sounds.SetMasterVolume(std::clamp(static_cast<float>(settings.number("volume", 1.0)), 0.0f, 1.0f));
        world.each<AudioSource>([&](const AudioSource& source) {
            self.sounds.SetCategoryVolume(source.group, std::clamp(static_cast<float>(settings.number("volume." + source.group, 1.0)), 0.0f, 1.0f));
        });

        for (auto& [source, playing] : self.sources) { playing.seen = false; }
        world.each<AudioSource>([&](AudioSource& source) {
            Impl::Playing& playing = self.sources[&source];
            playing.seen = true;
            if (!playing.started)
            {
                playing.started = true;
                if (source.playOnAwake) { self.start(source, playing, world); }
            }
            if (playing.stops != source.stopRequests)
            {
                playing.stops = source.stopRequests;
                if (playing.voice != 0) { self.sounds.Stop(playing.voice); playing.voice = 0; }
            }
            if (playing.plays != source.playRequests)
            {
                playing.plays = source.playRequests;
                if (playing.voice != 0) { self.sounds.Stop(playing.voice); }
                self.start(source, playing, world);
            }
            if (playing.voice != 0)
            {
                self.sounds.SetVolume(playing.voice, std::clamp(source.volume, 0.0f, 1.0f) * self.loudness(source.clip.id));
                if (source.is3D) { self.sounds.SetPosition(playing.voice, toXna(toRender(world, source.entity().transform().worldPosition()))); }
            }
        });
        std::erase_if(self.sources, [&](auto& entry) {
            if (entry.second.seen) { return false; }
            if (entry.second.voice != 0) { self.sounds.Stop(entry.second.voice); }
            return true;
        });
        for (const auto& [clip, voice] : std::exchange(self.carried, {})) { self.sounds.Stop(voice); }
        self.sounds.Update(seconds);
        if (self.sounds.State() == CnaEngine::Audio::AudioState::Silent) { self.problem("no sound: " + self.sounds.SilentReason()); }
    }

    void AudioPlayer::prepare(const World& world)
    {
        world.each<AudioSource>([&](const AudioSource& source) { if (source.playOnAwake) { (void)impl_->clip(source.clip.id); } });
    }

    void AudioPlayer::stopAll() { impl_->sounds.StopAll(); impl_->sources.clear(); impl_->carried.clear(); }

    void AudioPlayer::changeScene(const World& next)
    {
        // The old sources are gone: only what was noted of them can be used. Music that the next scene
        // begins with as well does not begin anew.
        std::unordered_set<Uuid> wanted;
        next.each<AudioSource>([&](const AudioSource& source) { if (source.playOnAwake && source.loop && !source.is3D) { wanted.insert(source.clip.id); } });
        for (const auto& [source, playing] : impl_->sources)
        {
            if (playing.voice == 0) { continue; }
            if (!playing.loops || !wanted.contains(playing.clip) || !impl_->carried.emplace(playing.clip, playing.voice).second) { impl_->sounds.Stop(playing.voice); }
        }
        impl_->sources.clear();
    }
    void AudioPlayer::setPaused(bool paused) { impl_->sounds.SetMuted(paused); }

    void AudioPlayer::preview(const Uuid& clip, float volume, float pitch, float pan)
    {
        stopPreview();
        impl_->clips.erase(clip);  // The file may be another one by now.
        const xna::Audio::SoundEffect* sound = impl_->clip(clip);
        if (sound == nullptr) { impl_->reported.clear(); return; }
        CnaEngine::Audio::VoiceOptions options;
        options.volume = std::clamp(volume, 0.0f, 1.0f) * impl_->loudness(clip);
        options.pitch = std::clamp(pitch, -1.0f, 1.0f);
        options.pan = std::clamp(pan, -1.0f, 1.0f);
        impl_->heard = impl_->sounds.Play(*sound, options);
        if (impl_->heard == 0) { impl_->problems.push_back("no sound: " + impl_->sounds.SilentReason()); }
    }

    void AudioPlayer::stopPreview()
    {
        if (impl_->heard != 0) { impl_->sounds.Stop(std::exchange(impl_->heard, 0)); }
    }

    bool AudioPlayer::listen(float seconds)
    {
        if (impl_->heard == 0) { return false; }
        impl_->sounds.Update(seconds);
        if (!impl_->sounds.IsPlaying(impl_->heard)) { impl_->heard = 0; }
        return impl_->heard != 0;
    }

    std::vector<std::string> AudioPlayer::takeProblems() { return std::exchange(impl_->problems, {}); }
}
