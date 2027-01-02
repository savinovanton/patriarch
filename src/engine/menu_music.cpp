#include "pat/engine/menu_music.hpp"

#include "pat/core/file_io.hpp"
#include "pat/core/path_utf8.hpp"

#include <SDL3/SDL.h>
#include <opus/opusfile.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <utility>
#include <vector>

namespace pat::engine {
namespace {
constexpr int kSampleRate = 48000;
constexpr int kChannels = 2;
constexpr int kBlockFrames = 960;
constexpr int kMaxCallbackBlocks = 8;
constexpr std::uintmax_t kMaxEncodedBytes = 32 * 1024 * 1024;
constexpr std::size_t kSoundCount = static_cast<std::size_t>(MenuMusic::Sound::Count);
constexpr std::array<const char*, kSoundCount> kSoundFiles{
    "click.wav", "pause.wav", "resume.wav", "speed.wav", "paper.wav", "confirm.wav"};

static_assert(std::atomic<unsigned>::is_always_lock_free);
static_assert(std::atomic<float>::is_always_lock_free);
static_assert(std::atomic<bool>::is_always_lock_free);

core::Error audio_error(const char* operation) {
    return {1, std::string(operation) + ": " + SDL_GetError()};
}

float approach(float current, float target, float step) {
    return current < target ? std::min(current + step, target) : std::max(current - step, target);
}

float bus_gain(int master, int bus, bool muted) {
    return muted ? 0.0f
                 : static_cast<float>(std::clamp(master, 0, 100)) *
                       static_cast<float>(std::clamp(bus, 0, 100)) / 10000.0f;
}

struct Track {
    // op_open_memory borrows encoded; only the audio callback uses decoder after creation.
    std::vector<std::uint8_t> encoded;
    OggOpusFile* decoder = nullptr;
    float fade = 0.0f;
    bool active = false;
    bool failed = false;
    std::atomic<bool> healthy{false};

    ~Track() {
        if (decoder != nullptr) {
            op_free(decoder);
        }
    }

    bool open(const std::filesystem::path& path) {
        std::error_code ec;
        const auto size = std::filesystem::file_size(path, ec);
        if (ec || size == 0 || size > kMaxEncodedBytes) {
            return false;
        }
        auto bytes = core::read_file_bytes(path);
        if (!bytes || bytes.value().size() > kMaxEncodedBytes) {
            return false;
        }
        encoded = std::move(bytes).value();
        int error = 0;
        decoder = op_open_memory(encoded.data(), encoded.size(), &error);
        if (decoder == nullptr || op_pcm_total(decoder, -1) <= 0) {
            if (decoder != nullptr) {
                op_free(decoder);
                decoder = nullptr;
            }
            return false;
        }
        healthy.store(true, std::memory_order_relaxed);
        return true;
    }

    // Bounded recovery: malformed input cannot monopolize the device thread.
    int read(float* samples, int frames) {
        for (int attempts = 0; attempts < 8; ++attempts) {
            const int count = op_read_float_stereo(decoder, samples, frames * kChannels);
            if (count > 0) {
                return count;
            }
            if (count == 0 && op_pcm_seek(decoder, 0) == 0) {
                continue;  // Concatenate the next loop without inserting silence.
            }
            if (count != OP_HOLE) {
                break;
            }
        }
        failed = true;
        healthy.store(false, std::memory_order_relaxed);
        active = false;
        return 0;
    }

    void mix(float* output, int frames, bool selected, const float* gain) {
        if (decoder == nullptr || failed) {
            return;
        }
        if (selected && !active) {
            if (op_pcm_seek(decoder, 0) != 0) {
                failed = true;
                healthy.store(false, std::memory_order_relaxed);
                return;
            }
            active = true;
        }
        if (!active) {
            return;
        }
        std::array<float, kBlockFrames * kChannels> samples{};
        int offset = 0;
        while (offset < frames && active) {
            const int count = read(samples.data(), frames - offset);
            if (count == 0) {
                break;
            }
            for (int i = 0; i < count; ++i) {
                fade = approach(fade, selected ? 1.0f : 0.0f, 1.0f / kSampleRate);
                for (int channel = 0; channel < kChannels; ++channel) {
                    output[(offset + i) * kChannels + channel] +=
                        samples[i * kChannels + channel] * fade * gain[offset + i];
                }
            }
            offset += count;
            if (!selected && fade == 0.0f) {
                active = false;
            }
        }
    }
};

std::vector<float> load_sound(const std::filesystem::path& path) {
    std::error_code ec;
    const auto size = std::filesystem::file_size(path, ec);
    if (ec || size == 0 || size > 1024 * 1024) {
        return {};
    }
    SDL_AudioSpec spec{};
    Uint8* bytes = nullptr;
    Uint32 length = 0;
    if (!SDL_LoadWAV(core::path_to_utf8(path).c_str(), &spec, &bytes, &length)) {
        return {};
    }
    std::vector<float> samples;
    // Interface assets are deliberately small PCM16 mono files. Decode them once, before playback.
    if (spec.format == SDL_AUDIO_S16LE && spec.channels == 1 && spec.freq == kSampleRate && length % 2 == 0 &&
        length <= 2 * kSampleRate * sizeof(std::int16_t)) {
        samples.reserve(length / 2);
        for (Uint32 i = 0; i < length; i += 2) {
            const auto value = static_cast<std::int16_t>(static_cast<unsigned>(bytes[i]) |
                                                         (static_cast<unsigned>(bytes[i + 1]) << 8));
            samples.push_back(static_cast<float>(value) / 32768.0f);
        }
    }
    SDL_free(bytes);
    return samples;
}
}  // namespace

struct MenuMusic::Impl {
    std::array<Track, 2> tracks;
    std::array<std::vector<float>, kSoundCount> sounds;
    struct Voice {
        std::size_t sound = kSoundCount;
        std::size_t position = 0;
    };
    std::array<Voice, 8> voices{};
    SDL_AudioStream* stream = nullptr;
    bool audio_initialized = false;
    // The main thread never takes an audio lock or touches a decoder/voice.
    std::atomic<unsigned> scene{static_cast<unsigned>(Scene::Stopped)};
    std::atomic<unsigned> requested_sounds{0};
    std::atomic<float> music_target{0.0f};
    std::atomic<float> interface_target{0.0f};
    std::atomic<bool> failed{false};
    std::atomic<bool> audible{false};
    float music_gain = 0.0f;
    float interface_gain = 0.0f;

    ~Impl() {
        // Joining the callback precedes release of its decoders, samples and atomics.
        if (stream != nullptr) {
            SDL_DestroyAudioStream(stream);
        }
        if (audio_initialized) {
            SDL_QuitSubSystem(SDL_INIT_AUDIO);
        }
    }

    void start_sounds() {
        const auto requested = requested_sounds.exchange(0, std::memory_order_relaxed);
        for (std::size_t sound = 0; sound < kSoundCount; ++sound) {
            if ((requested & (1u << sound)) == 0 || sounds[sound].empty()) {
                continue;
            }
            // Fixed polyphony; preserve existing tails instead of allocating or stealing voices.
            for (auto& voice : voices) {
                if (voice.sound == kSoundCount) {
                    voice = {sound, 0};
                    break;
                }
            }
        }
    }

    static void SDLCALL feed(void* userdata, SDL_AudioStream* output, int additional_bytes, int) {
        auto& self = *static_cast<Impl*>(userdata);
        int remaining = std::min(additional_bytes / static_cast<int>(sizeof(float) * kChannels),
                                 kMaxCallbackBlocks * kBlockFrames);
        self.start_sounds();
        for (int block = 0; block < kMaxCallbackBlocks && remaining > 0; ++block) {
            const int frames = std::min(remaining, kBlockFrames);
            std::array<float, kBlockFrames * kChannels> samples{};
            std::array<float, kBlockFrames> music_gains{};
            std::array<float, kBlockFrames> interface_gains{};
            const auto scene = static_cast<Scene>(self.scene.load(std::memory_order_relaxed));
            const float music_target = self.music_target.load(std::memory_order_relaxed);
            const float interface_target = self.interface_target.load(std::memory_order_relaxed);
            for (int i = 0; i < frames; ++i) {
                self.music_gain = approach(self.music_gain, music_target, 1.0f / (0.02f * kSampleRate));
                self.interface_gain =
                    approach(self.interface_gain, interface_target, 1.0f / (0.02f * kSampleRate));
                music_gains[i] = self.music_gain;
                interface_gains[i] = self.interface_gain;
            }
            self.tracks[0].mix(samples.data(), frames, scene == Scene::Menu, music_gains.data());
            self.tracks[1].mix(samples.data(), frames, scene == Scene::Campaign, music_gains.data());
            for (auto& voice : self.voices) {
                if (voice.sound == kSoundCount) {
                    continue;
                }
                const auto& sound = self.sounds[voice.sound];
                for (int i = 0; i < frames && voice.position < sound.size(); ++i, ++voice.position) {
                    const float sample = sound[voice.position] * interface_gains[i];
                    samples[i * kChannels] += sample;
                    samples[i * kChannels + 1] += sample;
                }
                if (voice.position == sound.size()) {
                    voice = {};
                }
            }
            for (int i = 0; i < frames * kChannels; ++i) {
                samples[i] = std::clamp(samples[i], -1.0f, 1.0f);
            }
            self.audible.store(self.tracks[0].active || self.tracks[1].active, std::memory_order_relaxed);
            if (!SDL_PutAudioStreamData(
                    output, samples.data(), frames * kChannels * static_cast<int>(sizeof(float)))) {
                self.failed.store(true, std::memory_order_relaxed);
                self.audible.store(false, std::memory_order_relaxed);
                return;
            }
            remaining -= frames;
        }
    }
};

MenuMusic::MenuMusic(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
MenuMusic::~MenuMusic() = default;

core::Result<std::unique_ptr<MenuMusic>> MenuMusic::create(const std::filesystem::path& path,
                                                           const Volume& volume) {
    return create(Assets{path, {}, {}}, volume);
}

core::Result<std::unique_ptr<MenuMusic>> MenuMusic::create(const Assets& assets, const Volume& volume) {
    using Result = core::Result<std::unique_ptr<MenuMusic>>;
    auto impl = std::make_unique<Impl>();
    const bool menu = impl->tracks[0].open(assets.menu);
    const bool campaign = impl->tracks[1].open(assets.campaign);
    bool has_sound = false;
    if (!assets.interface_directory.empty()) {
        for (std::size_t i = 0; i < kSoundCount; ++i) {
            impl->sounds[i] = load_sound(assets.interface_directory / kSoundFiles[i]);
            has_sound = has_sound || !impl->sounds[i].empty();
        }
    }
    if (!menu && !campaign && !has_sound) {
        return Result::err({1, "No readable music or interface audio assets"});
    }
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        return Result::err(audio_error("Cannot initialize audio"));
    }
    impl->audio_initialized = true;
    const SDL_AudioSpec spec{SDL_AUDIO_F32, kChannels, kSampleRate};
    impl->stream =
        SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, Impl::feed, impl.get());
    if (impl->stream == nullptr) {
        return Result::err(audio_error("Cannot open audio device"));
    }
    auto music = std::unique_ptr<MenuMusic>(new MenuMusic(std::move(impl)));
    music->set_volume(volume);
    // Callbacks stay alive for exit fades and interface sounds while music is stopped.
    if (!SDL_ResumeAudioStreamDevice(music->impl_->stream)) {
        return Result::err(audio_error("Cannot resume audio device"));
    }
    return Result::ok(std::move(music));
}

float MenuMusic::Volume::gain() const {
    return bus_gain(master, music, mute_unfocused && !focused);
}

float MenuMusic::Volume::interface_gain() const {
    return bus_gain(master, interface_volume, mute_unfocused && !focused);
}

void MenuMusic::set_volume(const Volume& volume) {
    impl_->music_target.store(volume.gain(), std::memory_order_relaxed);
    impl_->interface_target.store(volume.interface_gain(), std::memory_order_relaxed);
}

void MenuMusic::set_menu_visible(bool visible) {
    set_scene(visible ? Scene::Menu : Scene::Stopped);
}

void MenuMusic::set_scene(Scene scene) {
    impl_->scene.store(static_cast<unsigned>(scene), std::memory_order_relaxed);
}

void MenuMusic::play(Sound sound) {
    const auto index = static_cast<unsigned>(sound);
    if (index < kSoundCount && !impl_->failed.load(std::memory_order_relaxed) &&
        impl_->interface_target.load(std::memory_order_relaxed) > 0.0f) {
        impl_->requested_sounds.fetch_or(1u << index, std::memory_order_relaxed);
    }
}

bool MenuMusic::playing() const {
    if (impl_->failed.load(std::memory_order_relaxed)) {
        return false;
    }
    const auto scene = static_cast<Scene>(impl_->scene.load(std::memory_order_relaxed));
    return impl_->audible.load(std::memory_order_relaxed) ||
           (scene == Scene::Menu && impl_->tracks[0].healthy.load(std::memory_order_relaxed)) ||
           (scene == Scene::Campaign && impl_->tracks[1].healthy.load(std::memory_order_relaxed));
}

}  // namespace pat::engine
