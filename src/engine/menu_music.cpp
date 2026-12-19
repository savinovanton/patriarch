#include "pat/engine/menu_music.hpp"

#include "pat/core/file_io.hpp"

#include <SDL3/SDL.h>
#include <opus/opusfile.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace pat::engine {
namespace {
constexpr int kSampleRate = 48000;
constexpr int kChannels = 2;
constexpr int kBlockFrames = 960;
constexpr std::uintmax_t kMaxEncodedBytes = 32 * 1024 * 1024;

core::Error audio_error(const char* operation) {
    return {1, std::string(operation) + ": " + SDL_GetError()};
}
}  // namespace

struct MenuMusic::Impl {
    // op_open_memory borrows this compressed buffer; PCM is decoded one block at a time.
    std::vector<std::uint8_t> encoded;
    OggOpusFile* decoder = nullptr;
    SDL_AudioStream* stream = nullptr;
    bool audio_initialized = false;
    bool failed = false;
    bool active = false;
    bool menu_visible = false;
    float menu_gain = 0.0f;
    ogg_int64_t total_frames = 0;
    std::optional<float> requested_gain;  // Main thread only.

    ~Impl() {
        // Destruction joins the callback before releasing its decoder and borrowed bytes.
        if (stream != nullptr) {
            SDL_DestroyAudioStream(stream);
        }
        if (decoder != nullptr) {
            op_free(decoder);
        }
        if (audio_initialized) {
            SDL_QuitSubSystem(SDL_INIT_AUDIO);
        }
    }

    static void SDLCALL feed(void* userdata, SDL_AudioStream* output, int additional_bytes, int) {
        auto& self = *static_cast<Impl*>(userdata);
        std::array<float, kBlockFrames * kChannels> samples{};
        int remaining = additional_bytes / static_cast<int>(sizeof(float) * kChannels);
        int recoveries = 0;
        while (remaining > 0) {
            const int requested = std::min(remaining, kBlockFrames);
            int frames = requested;
            if (self.active && !self.failed) {
                frames = op_read_float_stereo(self.decoder, samples.data(), requested * kChannels);
                if (frames == 0) {
                    if (++recoveries > 8 || op_pcm_seek(self.decoder, 0) != 0) {
                        self.failed = true;
                    }
                    if (!self.failed) {
                        continue;
                    }
                } else if (frames < 0) {
                    if (frames == OP_HOLE && ++recoveries <= 8) {
                        continue;
                    }
                    self.failed = true;
                }
                if (self.failed) {
                    self.active = false;
                    frames = requested;
                    std::fill(samples.begin(), samples.end(), 0.0f);
                } else {
                    const auto first = op_pcm_tell(self.decoder) - frames;
                    for (int i = 0; i < frames; ++i) {
                        // Preserve the cadence and tail, fading only the last two seconds.
                        const auto position = first + i;
                        const float start =
                            std::clamp(static_cast<float>(position) / (0.25f * kSampleRate), 0.0f, 1.0f);
                        const float end = std::clamp(static_cast<float>(self.total_frames - position) /
                                                         (2.0f * kSampleRate),
                                                     0.0f,
                                                     1.0f);
                        const float step =
                            self.menu_visible ? 1.0f / (0.25f * kSampleRate) : -1.0f / kSampleRate;
                        self.menu_gain = std::clamp(self.menu_gain + step, 0.0f, 1.0f);
                        const float gain = start * end * self.menu_gain;
                        samples[i * kChannels] *= gain;
                        samples[i * kChannels + 1] *= gain;
                        if (!self.menu_visible && self.menu_gain == 0.0f) {
                            self.active = false;
                        }
                    }
                }
            } else {
                std::fill(samples.begin(), samples.end(), 0.0f);
            }
            if (!SDL_PutAudioStreamData(
                    output, samples.data(), frames * kChannels * static_cast<int>(sizeof(float)))) {
                self.failed = true;
                self.active = false;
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
    using Result = core::Result<std::unique_ptr<MenuMusic>>;
    std::error_code ec;
    const auto size = std::filesystem::file_size(path, ec);
    if (ec || size == 0 || size > kMaxEncodedBytes) {
        return Result::err({1, "Menu music file is missing, empty or exceeds 32 MiB"});
    }
    auto bytes = core::read_file_bytes(path);
    if (!bytes || bytes.value().size() > kMaxEncodedBytes) {
        return Result::err({1, "Cannot read menu music file"});
    }
    auto impl = std::make_unique<Impl>();
    impl->encoded = std::move(bytes).value();
    int error = 0;
    impl->decoder = op_open_memory(impl->encoded.data(), impl->encoded.size(), &error);
    if (impl->decoder == nullptr) {
        return Result::err({error, "Cannot decode menu music Opus file"});
    }
    impl->total_frames = op_pcm_total(impl->decoder, -1);
    if (impl->total_frames <= 0) {
        return Result::err({1, "Menu music has no seekable audio frames"});
    }
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        return Result::err(audio_error("Cannot initialize menu audio"));
    }
    impl->audio_initialized = true;
    const SDL_AudioSpec spec{SDL_AUDIO_F32, kChannels, kSampleRate};
    impl->stream =
        SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, Impl::feed, impl.get());
    if (impl->stream == nullptr) {
        return Result::err(audio_error("Cannot open menu audio device"));
    }
    auto music = std::unique_ptr<MenuMusic>(new MenuMusic(std::move(impl)));
    music->set_volume(volume);
    // Keep callbacks alive while stopped so exit fades need no main-thread polling.
    if (!SDL_ResumeAudioStreamDevice(music->impl_->stream)) {
        return Result::err(audio_error("Cannot resume menu audio device"));
    }
    return Result::ok(std::move(music));
}

float MenuMusic::Volume::gain() const {
    if (mute_unfocused && !focused) {
        return 0.0f;
    }
    return static_cast<float>(std::clamp(master, 0, 100)) * static_cast<float>(std::clamp(music, 0, 100)) /
           10000.0f;
}

void MenuMusic::set_volume(const Volume& volume) {
    const float gain = volume.gain();
    if (impl_->requested_gain == gain) {
        return;
    }
    impl_->requested_gain = gain;
    if (!SDL_SetAudioStreamGain(impl_->stream, gain) && SDL_LockAudioStream(impl_->stream)) {
        impl_->failed = true;
        impl_->active = false;
        SDL_UnlockAudioStream(impl_->stream);
    }
}

void MenuMusic::set_menu_visible(bool visible) {
    if (!SDL_LockAudioStream(impl_->stream)) {
        return;
    }
    if (!impl_->failed) {
        if (visible && !impl_->active) {
            if (op_pcm_seek(impl_->decoder, 0) != 0) {
                impl_->failed = true;
            } else {
                impl_->active = true;
                impl_->menu_gain = 1.0f;
            }
        }
        impl_->menu_visible = visible;
    }
    SDL_UnlockAudioStream(impl_->stream);
}

bool MenuMusic::playing() const {
    // Device operations precede the stream lock: SDL callbacks acquire locks in this order.
    SDL_AudioSpec spec{};
    if (!SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(impl_->stream), &spec, nullptr) ||
        !SDL_LockAudioStream(impl_->stream)) {
        return false;
    }
    const bool playing = impl_->active && !impl_->failed;
    SDL_UnlockAudioStream(impl_->stream);
    return playing;
}

}  // namespace pat::engine
