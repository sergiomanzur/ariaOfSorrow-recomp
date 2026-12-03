#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "config/config_system.hpp"
#include "symbols/cvaos_symbols.hpp"

namespace aria::audio {

// Canonical metadata for one BGM slot in constants/songs.h (IDs 0..45).
struct TrackMetadata {
    int songId = 0;
    const char* slug = "";       // e.g. "ruined_castle_corridor"
    const char* displayName = ""; // e.g. "Ruined Castle Corridor"
    bool defaultLoop = true;
};

// Decoded stereo float PCM track kept immutable after load so the audio
// callback can read it safely via shared_ptr without holding disk locks.
struct DecodedPcmTrack {
    uint32_t sampleRate = 48000;
    uint32_t frameCount = 0;
    uint32_t loopStart = 0;
    uint32_t loopEnd = 0; // 0 or frameCount => loop to end
    bool loop = true;
    float gain = 1.0f;
    std::string codec = "WAV"; // "WAV", "OGG", or "FLAC"
    // Interleaved stereo float samples in [-1.0, 1.0], size == frameCount * 2.
    std::vector<float> stereoSamples;
};

struct ReplacementTrackEntry {
    int songId = -1;
    std::string filePath;
    uint32_t loopStart = 0; // 0 = auto from WAV smpl chunk or start
    uint32_t loopEnd = 0;   // 0 = auto from WAV smpl chunk or EOF
    bool hasExplicitLoop = false;
    bool loop = true;
    float gain = 1.0f;
};

// Abstract guest IWRAM read/write view so AudioSystem works both against
// GBARecomp's live GBA bus (bus_read_u8/u16, bus_write_u8) and against raw
// IWRAM buffers in host unit tests.
struct GuestIwramAccess {
    std::function<uint8_t(uint32_t iwramOffset)> read8;
    std::function<uint16_t(uint32_t iwramOffset)> read16;
    std::function<void(uint32_t iwramOffset, uint8_t value)> write8;
};

struct AudioStatusSnapshot {
    aria::config::AudioMode mode = aria::config::AudioMode::Authentic;
    int currentSongId = -1;
    int bgmPlayerIndex = 0;
    bool guestPaused = false;
    bool replacementPlaying = false;
    bool compressedAudioEnabled = true;
    std::string activePackName;
    std::string activeTrackTitle;
    std::string activeTrackCodec;
    size_t loadedPackTrackCount = 0;
};

class AudioSystem {
public:
    static AudioSystem& Get();

    AudioSystem();
    ~AudioSystem() = default;

    // Configuration
    void SetConfig(const aria::config::AudioConfig& config);
    const aria::config::AudioConfig& GetConfig() const { return m_config; }

    // Provide read-only ROM bytes (for gSongTable[song].ms lookup at 0x27CD38).
    void SetRomData(const uint8_t* romData, size_t romSize);

    // Search roots (e.g. executable dir, working dir) where music/<pack>/ lives.
    void SetSearchDirs(std::vector<std::string> dirs);

    // Scan and index replacement tracks for `packName` (without decoding until
    // played). Returns number of discovered tracks.
    size_t LoadMusicPack(const std::string& packName);
    size_t GetIndexedTrackCount() const;
    std::string GetResolvedPackDir() const;

    // Decode WAV (8/16/24/32-bit PCM or 32-bit float + RIFF smpl loop),
    // Ogg Vorbis (stb_vorbis + LOOPSTART/LOOPLENGTH/LOOPEND), or
    // FLAC (dr_flac + Vorbis comment LOOPSTART/LOOPLENGTH/LOOPEND).
    static bool DecodeWavBytes(const uint8_t* data, size_t size, DecodedPcmTrack& outTrack);
    static bool DecodeWavFile(const std::string& path, DecodedPcmTrack& outTrack);
    static bool DecodeOggBytes(const uint8_t* data, size_t size, DecodedPcmTrack& outTrack);
    static bool DecodeOggFile(const std::string& path, DecodedPcmTrack& outTrack);
    static bool DecodeFlacBytes(const uint8_t* data, size_t size, DecodedPcmTrack& outTrack);
    static bool DecodeFlacFile(const std::string& path, DecodedPcmTrack& outTrack);
    static bool DecodeAudioFile(const std::string& path, DecodedPcmTrack& outTrack, bool allowCompressed = true);

    // Register an in-memory decoded track directly (useful for unit tests and
    // programmatic mods).
    void RegisterDecodedTrack(int songId, std::shared_ptr<const DecodedPcmTrack> track);
    void ClearRegisteredTracks();

    // Canonical BGM catalog (matches third_party/cvaos/include/constants/songs.h).
    static const TrackMetadata* GetTrackMetadata(int songId);
    static size_t GetTrackCatalogCount();

    // Determine which MP2K music player (0..7) owns a song ID using ROM gSongTable.
    int ResolveSongPlayer(int songId) const;

    // Hook called on PlaySong(u16 cmd) entry (0x080D7910) for immediate reaction
    // to song switches, STOP_SONG, AUDIO_STOP, AUDIO_PAUSE, AUDIO_RESUME.
    void OnPlaySong(uint16_t command);

    // Per-frame synchronization (guest thread, frame boundary):
    // - Tracks gCurrentSong / gAudioPaused / gMPlayVolume[0..7].current
    // - Switches/ducks/pauses host replacement OST seamlessly (savestate-safe)
    // - Mutes native GBA BGM player while replacement OST plays (preserving SFX)
    // - Applies independent Master / Music / SFX volume scaling to native MP2K
    //   players when non-1.0 (zero writes in default Authentic 100%/100%/100%).
    void SyncGuestAudio(const GuestIwramAccess& iwram, bool windowFocused = true);

    // Convenience overload for raw 32 KB IWRAM buffer (unit tests).
    void SyncGuestIwramBuffer(uint8_t* iwram, size_t iwramSize, bool windowFocused = true);

    // Host audio pull callback (stereo interleaved S16 at outputRate Hz).
    // Lock-light and allocation-free: renders active replacement track with
    // Catmull-Rom cubic resampling, sample-accurate looping, and smooth gain.
    // Returns true if non-silent replacement audio was mixed.
    bool RenderStereoS16(int16_t* dstInterleaved, size_t frameCount, uint32_t outputRate = 48000);

    bool IsReplacementAudioActive() const {
        return m_replacementActive.load(std::memory_order_acquire);
    }

    AudioStatusSnapshot GetStatusSnapshot() const;

    // Reset transient playback state (e.g. ROM reload or tests).
    void Reset();

private:
    std::shared_ptr<const DecodedPcmTrack> GetOrDecodeTrack(int songId);
    void StartReplacementSong(int songId);
    void StopReplacementSong();
    void ApplyNativePlayerVolume(const GuestIwramAccess& iwram,
                                 int playerIdx,
                                 uint8_t targetVolPublic) const;
    void RestoreNativePlayerVolume(const GuestIwramAccess& iwram,
                                   int playerIdx,
                                   uint16_t guestVolumeCurrent) const;

    aria::config::AudioConfig m_config;
    const uint8_t* m_romData = nullptr;
    size_t m_romSize = 0;

    std::vector<std::string> m_searchDirs;
    std::string m_loadedPackName;
    std::string m_resolvedPackDir;

    mutable std::mutex m_catalogMutex;
    std::unordered_map<int, ReplacementTrackEntry> m_packEntries;
    std::unordered_map<int, std::shared_ptr<const DecodedPcmTrack>> m_decodedCache;

    // Active playback state shared with RenderStereoS16 (guarded by m_playMutex)
    mutable std::mutex m_playMutex;
    std::shared_ptr<const DecodedPcmTrack> m_activeTrack;
    int m_playingSongId = -1;
    double m_playCursor = 0.0; // fractional frame position in source track
    float m_smoothedGain = 0.0f;

    std::atomic<float> m_targetGain{0.0f};
    std::atomic<bool> m_guestPaused{false};
    std::atomic<bool> m_replacementActive{false};
    std::atomic<int> m_lastObservedSong{-1};
    std::atomic<int> m_lastBgmPlayer{0};

    // Track whether we modified native GBA MP2K track volumes so we restore
    // cleanly when returning to Authentic 100% volume or leaving replacement mode.
    bool m_nativeVolumeModified[aria::symbols::cvaos_us::Iwram::MPLAY_COUNT] = {};
};

} // namespace aria::audio
