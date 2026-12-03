#include "audio/sdl_audio_output.hpp"
#include "audio/audio_system.hpp"

#include <cstring>
#include <iostream>

#if defined(GBARECOMP_HAVE_SDL2) || defined(__ANDROID__)
#include <SDL.h>
#endif

namespace aria::audio {

#if defined(GBARECOMP_HAVE_SDL2) || defined(__ANDROID__)
namespace {
void SdlReplacementAudioCallback(void* userdata, Uint8* stream, int len) {
    if (!stream || len <= 0) return;
    const uint32_t rate = userdata ? *static_cast<const uint32_t*>(userdata) : 48000u;
    const size_t frameCount = static_cast<size_t>(len) / (2 * sizeof(int16_t));
    AudioSystem::Get().RenderStereoS16(reinterpret_cast<int16_t*>(stream), frameCount, rate);
}
} // namespace
#endif

SdlAudioOutput& SdlAudioOutput::Get() {
    static SdlAudioOutput instance;
    return instance;
}

SdlAudioOutput::~SdlAudioOutput() {
    Shutdown();
}

bool SdlAudioOutput::EnsureOpened() {
#if defined(GBARECOMP_HAVE_SDL2) || defined(__ANDROID__)
    if (m_deviceId != 0) return true;
    if (m_openFailed) return false;

    if ((SDL_WasInit(SDL_INIT_AUDIO) & SDL_INIT_AUDIO) == 0) {
        if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
            m_openFailed = true;
            return false;
        }
    }

    SDL_AudioSpec want{};
    SDL_AudioSpec have{};
    want.freq = 48000;
    want.format = AUDIO_S16LSB;
    want.channels = 2;
    want.samples = 1024;
    want.callback = SdlReplacementAudioCallback;
    want.userdata = &m_outputRate;

    SDL_AudioDeviceID dev = SDL_OpenAudioDevice(
        nullptr, 0, &want, &have, SDL_AUDIO_ALLOW_FREQUENCY_CHANGE);
    if (dev == 0) {
        std::cerr << "[WARN] Replacement OST SDL_OpenAudioDevice failed: "
                  << SDL_GetError() << "\n";
        m_openFailed = true;
        return false;
    }

    m_deviceId = static_cast<uint32_t>(dev);
    m_outputRate = (have.freq > 0) ? static_cast<uint32_t>(have.freq) : 48000u;
    m_playing = false;
    std::cout << "[INFO] Replacement OST audio device opened (" << m_outputRate
              << " Hz Stereo S16)\n";
    return true;
#else
    return false;
#endif
}

void SdlAudioOutput::UpdatePlaybackState(bool shouldPlay) {
#if defined(GBARECOMP_HAVE_SDL2) || defined(__ANDROID__)
    if (shouldPlay) {
        if (!EnsureOpened()) return;
        if (!m_playing) {
            SDL_PauseAudioDevice(static_cast<SDL_AudioDeviceID>(m_deviceId), 0);
            m_playing = true;
        }
    } else if (m_deviceId != 0 && m_playing) {
        SDL_PauseAudioDevice(static_cast<SDL_AudioDeviceID>(m_deviceId), 1);
        m_playing = false;
    }
#else
    (void)shouldPlay;
#endif
}

void SdlAudioOutput::Shutdown() {
#if defined(GBARECOMP_HAVE_SDL2) || defined(__ANDROID__)
    if (m_deviceId != 0) {
        SDL_CloseAudioDevice(static_cast<SDL_AudioDeviceID>(m_deviceId));
        m_deviceId = 0;
        m_playing = false;
    }
#endif
}

} // namespace aria::audio
