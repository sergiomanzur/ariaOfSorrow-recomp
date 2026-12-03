#pragma once

#include <cstdint>

namespace aria::audio {

// Thin RAII SDL2 stereo audio output device for P8 replacement soundtracks.
// Lazily opens a 48 kHz Stereo S16 device only when a replacement track is
// actually playing, so Authentic mode incurs zero extra audio devices or CPU.
class SdlAudioOutput {
public:
    static SdlAudioOutput& Get();

    // Called from the guest frame hook after AudioSystem::SyncGuestAudio().
    // Opens/unpauses the SDL2 output stream when `shouldPlay` is true, or
    // pauses it cleanly when replacement audio stops.
    void UpdatePlaybackState(bool shouldPlay);

    void Shutdown();

    bool IsOpen() const { return m_deviceId != 0; }
    uint32_t GetOutputRate() const { return m_outputRate; }

private:
    SdlAudioOutput() = default;
    ~SdlAudioOutput();

    bool EnsureOpened();

    uint32_t m_deviceId = 0; // SDL_AudioDeviceID (0 = closed)
    uint32_t m_outputRate = 48000;
    bool m_playing = false;
    bool m_openFailed = false;
};

} // namespace aria::audio
