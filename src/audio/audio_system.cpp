#include "audio/audio_system.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "mods/mod_manager.hpp"

namespace aria::audio {
namespace {

using namespace aria::symbols::cvaos_us;

// Verified from third_party/cvaos/sound/music_player_table.inc
constexpr uint32_t kMPlayTrackBases[Iwram::MPLAY_COUNT] = {
    Iwram::MPLAY_TRACK_0, Iwram::MPLAY_TRACK_1, Iwram::MPLAY_TRACK_2, Iwram::MPLAY_TRACK_3,
    Iwram::MPLAY_TRACK_4, Iwram::MPLAY_TRACK_5, Iwram::MPLAY_TRACK_6, Iwram::MPLAY_TRACK_7,
};
constexpr size_t kMPlayTrackCounts[Iwram::MPLAY_COUNT] = {7, 5, 1, 1, 1, 1, 1, 1};

// Verified from third_party/cvaos/include/constants/songs.h (MUS_DUMMY..MUS_45)
constexpr TrackMetadata kTrackCatalog[] = {
    {0,  "silence",                  "Silence",                     false},
    {1,  "clock_tower",              "Clock Tower",                 true},
    {2,  "ruined_castle_corridor",   "Ruined Castle Corridor",      true},
    {3,  "underground_reservoir",    "Underground Reservoir",       true},
    {4,  "castle_top_floor",         "Demon Castle Top Floor",      true},
    {5,  "dance_hall",               "Dance Hall",                  true},
    {6,  "phantom_palace",           "Phantom Palace",              true},
    {7,  "castle_study",             "Demon Castle Study",          true},
    {8,  "chapel",                   "Chapel",                      true},
    {9,  "forgotten_garden",         "Forgotten Garden",            true},
    {10, "purgatory_arena",          "The Purgatory Arena",         true},
    {11, "sacred_cave",              "Sacred Cave",                 true},
    {12, "chaotic_realm",            "Chaotic Realm",               true},
    {13, "hammer_company",           "Hammer Company",              true},
    {14, "name_entry",               "Name Entry",                  true},
    {15, "game_over",                "Game Over",                   false},
    {16, "confrontation",            "Confrontation",               true},
    {17, "formidable_foe",           "A Formidable Foe Appears",    true},
    {18, "final_decisive_battle",    "Final Decisive Battle",       true},
    {19, "battle_for_the_throne",    "Battle for the Throne",       true},
    {20, "dont_wait_until_night",    "Don't Wait Until Night",      true},
    {21, "prologue",                 "Prologue ~ Mina's Theme",     true},
    {22, "premonition",              "Premonition",                 true},
    {23, "premonition_2",            "Premonition (Alt)",           true},
    {24, "ending",                   "Ending",                      false},
    {25, "premonition_3",            "Premonition (Event)",         true},
    {26, "staff_roll",               "Staff Roll",                  false},
    {27, "black_sun",                "Black Sun",                   true},
    {28, "sacred_cave_2",            "Sacred Cave (Event)",         true},
    {29, "prologue_2",               "Prologue (Event)",            true},
    {30, "hammer_company_2",         "Hammer Company (Alt)",        true},
    {31, "battle_against_chaos",     "Battle Against Chaos",        true},
    {32, "purification_ending",      "Purification ~ Ending",       false},
    {33, "fate_of_the_devil",        "Fate of the Devil",           true},
    {34, "fate_of_the_devil_2",      "Fate of the Devil (Alt)",     true},
    {35, "youre_not_alone",          "You're Not Alone",            true},
    {36, "youre_not_alone_2",        "You're Not Alone (Alt)",      true},
    {37, "ambient_01",               "Ambient 1",                   true},
    {38, "ambient_02",               "Ambient 2",                   true},
    {39, "ambient_03",               "Ambient 3",                   true},
    {40, "ambient_04",               "Ambient 4",                   true},
    {41, "ambient_05",               "Ambient 5",                   true},
    {42, "ambient_06",               "Ambient 6",                   true},
    {43, "ambient_07",               "Ambient 7",                   true},
    {44, "ambient_08",               "Ambient 8",                   true},
    {45, "ambient_09",               "Ambient 9",                   true},
};

constexpr size_t kTrackCatalogCount = sizeof(kTrackCatalog) / sizeof(kTrackCatalog[0]);

// Fallback song -> music player map for the 7 BGM songs that use player 1
// in sound/song_table.inc (used only if ROM bytes aren't attached yet).
int FallbackSongPlayer(int songId) {
    switch (songId) {
        case 23: // MUS_PREMONITION_2
        case 29: // MUS_PROLOGUE_2
        case 30: // MUS_HAMMER_COMPANY_2
        case 34: // MUS_FATE_OF_THE_DEVIL_2
        case 36: // MUS_YOURE_NOT_ALONE_2
        case 43: // MUS_43
        case 44: // MUS_44
            return 1;
        default:
            return 0;
    }
}

uint16_t ReadLE16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

uint32_t ReadLE32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

std::string Trim(const std::string& s) {
    const auto b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    const auto e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

std::string ToLower(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

// Catmull-Rom 4-point cubic interpolation
inline float CubicHermite(float y0, float y1, float y2, float y3, float t) {
    const float a0 = -0.5f * y0 + 1.5f * y1 - 1.5f * y2 + 0.5f * y3;
    const float a1 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
    const float a2 = -0.5f * y0 + 0.5f * y2;
    const float a3 = y1;
    return ((a0 * t + a1) * t + a2) * t + a3;
}

inline uint32_t WrapSampleIndex(int64_t idx, uint32_t frameCount, bool loop,
                                uint32_t loopStart, uint32_t loopEnd) {
    if (frameCount == 0) return 0;
    const uint32_t effEnd = (loopEnd > loopStart && loopEnd <= frameCount) ? loopEnd : frameCount;
    if (loop && effEnd > loopStart) {
        if (idx >= static_cast<int64_t>(effEnd)) {
            const uint32_t span = effEnd - loopStart;
            return loopStart + static_cast<uint32_t>((idx - loopStart) % span);
        }
        if (idx < 0) return 0;
        return static_cast<uint32_t>(idx);
    }
    if (idx < 0) return 0;
    if (idx >= static_cast<int64_t>(frameCount)) return frameCount - 1;
    return static_cast<uint32_t>(idx);
}

} // namespace

AudioSystem& AudioSystem::Get() {
    static AudioSystem instance;
    return instance;
}

AudioSystem::AudioSystem() = default;

void AudioSystem::SetConfig(const aria::config::AudioConfig& config) {
    const std::string prevPack = m_config.replacementMusicPack;
    const auto prevMode = m_config.mode;
    const bool prevCompressed = m_config.enableCompressedAudio;
    m_config = config;
    m_config.masterVolume = std::clamp(m_config.masterVolume, 0.0f, 1.0f);
    m_config.musicVolume = std::clamp(m_config.musicVolume, 0.0f, 1.0f);
    m_config.sfxVolume = std::clamp(m_config.sfxVolume, 0.0f, 1.0f);

    if (m_config.mode != aria::config::AudioMode::Replacement) {
        StopReplacementSong();
    } else if (m_config.replacementMusicPack != prevPack ||
               prevMode != m_config.mode ||
               prevCompressed != m_config.enableCompressedAudio) {
        if (!m_config.replacementMusicPack.empty()) {
            LoadMusicPack(m_config.replacementMusicPack);
        }
    }
}

void AudioSystem::SetRomData(const uint8_t* romData, size_t romSize) {
    m_romData = romData;
    m_romSize = romSize;
}

void AudioSystem::SetSearchDirs(std::vector<std::string> dirs) {
    m_searchDirs = std::move(dirs);
}

const TrackMetadata* AudioSystem::GetTrackMetadata(int songId) {
    if (songId < 0 || static_cast<size_t>(songId) >= kTrackCatalogCount) {
        return nullptr;
    }
    return &kTrackCatalog[songId];
}

size_t AudioSystem::GetTrackCatalogCount() {
    return kTrackCatalogCount;
}

int AudioSystem::ResolveSongPlayer(int songId) const {
    if (songId < 0) return 0;
    if (m_romData && m_romSize >= RomTables::SONG_TABLE +
            (static_cast<size_t>(songId) + 1) * RomTables::SONG_ENTRY_SIZE) {
        const size_t off = RomTables::SONG_TABLE +
            static_cast<size_t>(songId) * RomTables::SONG_ENTRY_SIZE + 4;
        const uint16_t ms = ReadLE16(m_romData + off);
        if (ms < Iwram::MPLAY_COUNT) {
            return static_cast<int>(ms);
        }
    }
    return FallbackSongPlayer(songId);
}

bool AudioSystem::DecodeWavBytes(const uint8_t* data, size_t size, DecodedPcmTrack& outTrack) {
    outTrack = DecodedPcmTrack{};
    if (!data || size < 44) return false;
    if (std::memcmp(data, "RIFF", 4) != 0 || std::memcmp(data + 8, "WAVE", 4) != 0) {
        return false;
    }

    uint16_t audioFormat = 0;
    uint16_t channels = 0;
    uint32_t sampleRate = 0;
    uint16_t bitsPerSample = 0;
    bool foundFmt = false;
    const uint8_t* pcmPtr = nullptr;
    size_t pcmBytes = 0;
    bool hasSmplLoop = false;
    uint32_t smplLoopStart = 0;
    uint32_t smplLoopEnd = 0;

    size_t pos = 12;
    while (pos + 8 <= size) {
        const uint8_t* chunkId = data + pos;
        const uint32_t chunkSize = ReadLE32(data + pos + 4);
        const size_t dataStart = pos + 8;
        if (dataStart > size || chunkSize > size - dataStart) {
            break;
        }

        if (std::memcmp(chunkId, "fmt ", 4) == 0 && chunkSize >= 16) {
            audioFormat = ReadLE16(data + dataStart + 0);
            channels = ReadLE16(data + dataStart + 2);
            sampleRate = ReadLE32(data + dataStart + 4);
            bitsPerSample = ReadLE16(data + dataStart + 14);
            if (audioFormat == 0xFFFE && chunkSize >= 40) {
                audioFormat = ReadLE16(data + dataStart + 24);
            }
            foundFmt = true;
        } else if (std::memcmp(chunkId, "data", 4) == 0) {
            pcmPtr = data + dataStart;
            pcmBytes = chunkSize;
        } else if (std::memcmp(chunkId, "smpl", 4) == 0 && chunkSize >= 36) {
            const uint32_t numLoops = ReadLE32(data + dataStart + 28);
            if (numLoops >= 1 && chunkSize >= 36 + 24) {
                smplLoopStart = ReadLE32(data + dataStart + 36 + 8);
                smplLoopEnd = ReadLE32(data + dataStart + 36 + 12) + 1;
                hasSmplLoop = true;
            }
        }

        // RIFF chunks are word-aligned (padded by 1 byte when chunkSize is odd).
        const size_t advance = static_cast<size_t>(chunkSize) + (chunkSize & 1u);
        if (advance > size - dataStart) break;
        pos = dataStart + advance;
    }

    if (!foundFmt || !pcmPtr || pcmBytes == 0) return false;
    if ((channels != 1 && channels != 2) || sampleRate < 4000 || sampleRate > 192000) {
        return false;
    }
    const bool isPcm = (audioFormat == 1) &&
        (bitsPerSample == 8 || bitsPerSample == 16 || bitsPerSample == 24 || bitsPerSample == 32);
    const bool isFloat = (audioFormat == 3) && (bitsPerSample == 32);
    if (!isPcm && !isFloat) return false;

    const size_t bytesPerSample = bitsPerSample / 8;
    const size_t bytesPerFrame = bytesPerSample * channels;
    const size_t frameCount = pcmBytes / bytesPerFrame;
    if (frameCount == 0) return false;

    auto readSample = [&](const uint8_t* p) -> float {
        if (isFloat) {
            float f = 0.0f;
            std::memcpy(&f, p, sizeof(float));
            return std::clamp(f, -1.0f, 1.0f);
        }
        if (bitsPerSample == 8) {
            return (static_cast<float>(p[0]) - 128.0f) / 128.0f;
        }
        if (bitsPerSample == 16) {
            const int16_t s = static_cast<int16_t>(ReadLE16(p));
            return static_cast<float>(s) / 32768.0f;
        }
        if (bitsPerSample == 24) {
            int32_t v = static_cast<int32_t>(p[0]) |
                        (static_cast<int32_t>(p[1]) << 8) |
                        (static_cast<int32_t>(p[2]) << 16);
            if (v & 0x800000) v |= ~0xFFFFFF;
            return static_cast<float>(v) / 8388608.0f;
        }
        const int32_t v = static_cast<int32_t>(ReadLE32(p));
        return static_cast<float>(v) / 2147483648.0f;
    };

    outTrack.sampleRate = sampleRate;
    outTrack.frameCount = static_cast<uint32_t>(frameCount);
    outTrack.stereoSamples.resize(frameCount * 2);

    for (size_t i = 0; i < frameCount; ++i) {
        const uint8_t* framePtr = pcmPtr + i * bytesPerFrame;
        const float left = readSample(framePtr);
        const float right = (channels == 2) ? readSample(framePtr + bytesPerSample) : left;
        outTrack.stereoSamples[i * 2 + 0] = left;
        outTrack.stereoSamples[i * 2 + 1] = right;
    }

    if (hasSmplLoop && smplLoopEnd > smplLoopStart && smplLoopEnd <= outTrack.frameCount) {
        outTrack.loopStart = smplLoopStart;
        outTrack.loopEnd = smplLoopEnd;
        outTrack.loop = true;
    } else {
        outTrack.loopStart = 0;
        outTrack.loopEnd = outTrack.frameCount;
    }
    return true;
}

bool AudioSystem::DecodeWavFile(const std::string& path, DecodedPcmTrack& outTrack) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f.is_open()) return false;
    const std::streamsize sz = f.tellg();
    if (sz < 44 || sz > 256 * 1024 * 1024) return false; // 256 MB safety cap
    f.seekg(0, std::ios::beg);
    std::vector<uint8_t> bytes(static_cast<size_t>(sz));
    if (!f.read(reinterpret_cast<char*>(bytes.data()), sz)) return false;
    return DecodeWavBytes(bytes.data(), bytes.size(), outTrack);
}

size_t AudioSystem::LoadMusicPack(const std::string& packName) {
    namespace fs = std::filesystem;
    std::unordered_map<int, ReplacementTrackEntry> discovered;
    fs::path resolvedDir;

    std::vector<fs::path> candidates;
    if (!packName.empty()) {
        fs::path direct(packName);
        if (direct.is_absolute()) {
            candidates.push_back(direct);
        }
        for (const auto& root : m_searchDirs) {
            if (root.empty()) continue;
            candidates.push_back(fs::path(root) / "music" / packName);
            candidates.push_back(fs::path(root) / "assets" / "music" / packName);
        }
        candidates.push_back(fs::path("music") / packName);
        candidates.push_back(fs::path("assets") / "music" / packName);
    }

    std::error_code ec;
    for (const auto& dir : candidates) {
        if (fs::exists(dir, ec) && fs::is_directory(dir, ec)) {
            resolvedDir = dir;
            break;
        }
    }

    // Build ordered scan directories: base pack first, then active P6 mod audio
    // overlays from lowest to highest priority so higher-priority mods win.
    std::vector<fs::path> scanDirs;
    if (!resolvedDir.empty()) {
        scanDirs.push_back(resolvedDir);
    }
    {
        auto modAudioDirs = aria::mods::ModManager::Get().GetAudioOverlayDirectories();
        // GetAudioOverlayDirectories returns highest-priority first; scan lowest first so highest wins.
        for (auto it = modAudioDirs.rbegin(); it != modAudioDirs.rend(); ++it) {
            scanDirs.push_back(*it);
        }
    }

    std::vector<std::string> extensions;
    if (m_config.enableCompressedAudio) {
        extensions = {".flac", ".ogg", ".wav"};
    } else {
        extensions = {".wav"};
    }

    for (const auto& dir : scanDirs) {
        // 1. Auto-discover files matching <NN>_<slug>.<ext>, <NN>.<ext>, <N>.<ext>, or <slug>.<ext>
        for (const auto& meta : kTrackCatalog) {
            if (meta.songId <= 0) continue;
            char id2[8];
            std::snprintf(id2, sizeof(id2), "%02d", meta.songId);
            const std::string stems[] = {
                std::string(id2) + "_" + meta.slug,
                std::string(id2),
                std::to_string(meta.songId),
                std::string(meta.slug),
            };
            bool found = false;
            for (const auto& ext : extensions) {
                for (const auto& stem : stems) {
                    const fs::path p = dir / (stem + ext);
                    if (fs::exists(p, ec) && fs::is_regular_file(p, ec)) {
                        ReplacementTrackEntry entry;
                        entry.songId = meta.songId;
                        entry.filePath = p.string();
                        entry.loop = meta.defaultLoop;
                        discovered[meta.songId] = std::move(entry);
                        found = true;
                        break;
                    }
                }
                if (found) break;
            }
        }

        // 2. Parse optional pack.ini overrides (filename, loopStart, loopEnd, gain)
        const fs::path manifestPath = dir / "pack.ini";
        if (fs::exists(manifestPath, ec) && fs::is_regular_file(manifestPath, ec)) {
            std::ifstream mf(manifestPath);
            std::string line;
            std::string section;
            while (std::getline(mf, line)) {
                std::string t = Trim(line);
                if (t.empty() || t[0] == '#' || t[0] == ';') continue;
                if (t.front() == '[' && t.back() == ']') {
                    section = ToLower(Trim(t.substr(1, t.size() - 2)));
                    continue;
                }
                if (section != "tracks") continue;
                const auto eq = t.find('=');
                if (eq == std::string::npos) continue;
                const std::string keyStr = Trim(t.substr(0, eq));
                const std::string valStr = Trim(t.substr(eq + 1));
                int songId = -1;
                try {
                    songId = std::stoi(keyStr);
                } catch (...) {
                    const std::string keyLower = ToLower(keyStr);
                    for (const auto& meta : kTrackCatalog) {
                        if (keyLower == meta.slug) {
                            songId = meta.songId;
                            break;
                        }
                    }
                }
                if (songId <= 0 || static_cast<size_t>(songId) >= kTrackCatalogCount) continue;

                // Comma-separated: file.{flac|ogg|wav} [, loopStart [, loopEnd [, gain]]]
                std::vector<std::string> parts;
                std::stringstream ss(valStr);
                std::string item;
                while (std::getline(ss, item, ',')) {
                    parts.push_back(Trim(item));
                }
                if (parts.empty() || parts[0].empty()) continue;

                const fs::path trackPath = fs::path(parts[0]).is_absolute()
                    ? fs::path(parts[0])
                    : (dir / parts[0]);
                if (!fs::exists(trackPath, ec) || !fs::is_regular_file(trackPath, ec)) continue;
                const std::string extLower = ToLower(trackPath.extension().string());
                if (!m_config.enableCompressedAudio && (extLower == ".ogg" || extLower == ".flac")) {
                    continue;
                }

                ReplacementTrackEntry entry;
                entry.songId = songId;
                entry.filePath = trackPath.string();
                entry.loop = kTrackCatalog[songId].defaultLoop;
                try {
                    if (parts.size() >= 2 && !parts[1].empty()) {
                        entry.loopStart = static_cast<uint32_t>(std::stoul(parts[1]));
                        entry.hasExplicitLoop = true;
                    }
                    if (parts.size() >= 3 && !parts[2].empty()) {
                        entry.loopEnd = static_cast<uint32_t>(std::stoul(parts[2]));
                        entry.hasExplicitLoop = true;
                    }
                    if (parts.size() >= 4 && !parts[3].empty()) {
                        entry.gain = std::clamp(std::stof(parts[3]), 0.0f, 4.0f);
                    }
                } catch (...) {
                }
                discovered[songId] = std::move(entry);
            }
        }
    }

    std::lock_guard<std::mutex> lock(m_catalogMutex);
    m_loadedPackName = packName;
    m_resolvedPackDir = resolvedDir.string();
    m_packEntries = std::move(discovered);
    m_decodedCache.clear();
    return m_packEntries.size();
}

size_t AudioSystem::GetIndexedTrackCount() const {
    std::lock_guard<std::mutex> lock(m_catalogMutex);
    return std::max(m_packEntries.size(), m_decodedCache.size());
}

std::string AudioSystem::GetResolvedPackDir() const {
    std::lock_guard<std::mutex> lock(m_catalogMutex);
    return m_resolvedPackDir;
}

void AudioSystem::RegisterDecodedTrack(int songId, std::shared_ptr<const DecodedPcmTrack> track) {
    if (songId < 0 || !track || track->frameCount == 0) return;
    std::lock_guard<std::mutex> lock(m_catalogMutex);
    m_decodedCache[songId] = std::move(track);
}

void AudioSystem::ClearRegisteredTracks() {
    StopReplacementSong();
    std::lock_guard<std::mutex> lock(m_catalogMutex);
    m_packEntries.clear();
    m_decodedCache.clear();
    m_loadedPackName.clear();
    m_resolvedPackDir.clear();
}

std::shared_ptr<const DecodedPcmTrack> AudioSystem::GetOrDecodeTrack(int songId) {
    ReplacementTrackEntry entry;
    bool hasEntry = false;
    {
        std::lock_guard<std::mutex> lock(m_catalogMutex);
        auto it = m_decodedCache.find(songId);
        if (it != m_decodedCache.end()) {
            return it->second;
        }
        auto pit = m_packEntries.find(songId);
        if (pit != m_packEntries.end()) {
            entry = pit->second;
            hasEntry = true;
        }
    }
    if (!hasEntry) return nullptr;

    auto decoded = std::make_shared<DecodedPcmTrack>();
    if (!DecodeAudioFile(entry.filePath, *decoded, m_config.enableCompressedAudio)) {
        return nullptr;
    }
    decoded->gain = entry.gain;
    decoded->loop = entry.loop;
    if (entry.hasExplicitLoop) {
        decoded->loopStart = std::min(entry.loopStart, decoded->frameCount);
        decoded->loopEnd = (entry.loopEnd > decoded->loopStart && entry.loopEnd <= decoded->frameCount)
            ? entry.loopEnd
            : decoded->frameCount;
    }

    std::lock_guard<std::mutex> lock(m_catalogMutex);
    m_decodedCache[songId] = decoded;
    return decoded;
}

void AudioSystem::StartReplacementSong(int songId) {
    auto track = GetOrDecodeTrack(songId);
    if (!track) {
        StopReplacementSong();
        return;
    }
    std::lock_guard<std::mutex> lock(m_playMutex);
    if (m_playingSongId == songId && m_activeTrack == track) {
        m_replacementActive.store(true, std::memory_order_release);
        return;
    }
    m_activeTrack = std::move(track);
    m_playingSongId = songId;
    m_playCursor = 0.0;
    m_smoothedGain = 0.0f; // smooth fade-in
    m_replacementActive.store(true, std::memory_order_release);
}

void AudioSystem::StopReplacementSong() {
    m_targetGain.store(0.0f, std::memory_order_release);
    m_replacementActive.store(false, std::memory_order_release);
    std::lock_guard<std::mutex> lock(m_playMutex);
    m_activeTrack.reset();
    m_playingSongId = -1;
    m_playCursor = 0.0;
    m_smoothedGain = 0.0f;
}

void AudioSystem::OnPlaySong(uint16_t command) {
    // Mirrors PlaySong() in third_party/cvaos/src/engine/sound.c:356
    constexpr uint16_t kStopSongFlag = 0x8000u;
    constexpr uint16_t kAudioStop    = 0x1000u;
    constexpr uint16_t kAudioPause   = 0x1002u;
    constexpr uint16_t kAudioResume  = 0x1003u;

    if (command < RomTables::MUS_COUNT) {
        m_lastObservedSong.store(static_cast<int>(command), std::memory_order_release);
        m_lastBgmPlayer.store(ResolveSongPlayer(command), std::memory_order_release);
        if (m_config.mode == aria::config::AudioMode::Replacement) {
            if (command == 0) {
                StopReplacementSong();
            } else {
                StartReplacementSong(static_cast<int>(command));
            }
        }
        return;
    }

    if (command & kStopSongFlag) {
        const uint16_t stoppedId = command & 0x0FFFu;
        if (stoppedId < RomTables::MUS_COUNT &&
            stoppedId == static_cast<uint16_t>(m_playingSongId)) {
            StopReplacementSong();
        }
        return;
    }

    if (command == kAudioStop) {
        m_guestPaused.store(false, std::memory_order_release);
        StopReplacementSong();
    } else if (command == kAudioPause) {
        m_guestPaused.store(true, std::memory_order_release);
    } else if (command == kAudioResume) {
        m_guestPaused.store(false, std::memory_order_release);
    }
}

void AudioSystem::ApplyNativePlayerVolume(const GuestIwramAccess& iwram,
                                          int playerIdx,
                                          uint8_t targetVolPublic) const {
    if (playerIdx < 0 || static_cast<size_t>(playerIdx) >= Iwram::MPLAY_COUNT) return;
    const uint32_t base = kMPlayTrackBases[playerIdx];
    const size_t count = kMPlayTrackCounts[playerIdx];
    const uint8_t clamped = std::min<uint8_t>(targetVolPublic, 64);

    for (size_t t = 0; t < count; ++t) {
        const uint32_t trackOff = base + static_cast<uint32_t>(t * Iwram::MP2K_TRACK_SIZE);
        const uint8_t status = iwram.read8(trackOff + Iwram::MP2K_TRACK_STATUS);
        if (status & Iwram::MPT_FLG_EXIST) {
            const uint8_t curVol = iwram.read8(trackOff + Iwram::MP2K_TRACK_VOL_PUB);
            if (curVol != clamped) {
                iwram.write8(trackOff + Iwram::MP2K_TRACK_VOL_PUB, clamped);
                iwram.write8(trackOff + Iwram::MP2K_TRACK_STATUS,
                             static_cast<uint8_t>(status | Iwram::MPT_FLG_VOLCHG));
            }
        }
    }
}

void AudioSystem::RestoreNativePlayerVolume(const GuestIwramAccess& iwram,
                                            int playerIdx,
                                            uint16_t guestVolumeCurrent) const {
    // m4aMPlayVolumeControl maps volume 0..255 -> volPublic = volume / 4 (0..63),
    // and gMPlayVolume[p].current holds volume * 16 (0..0xFF0), so current / 64 = 0..63.
    const uint8_t restored = static_cast<uint8_t>(std::min<uint32_t>(guestVolumeCurrent >> 6, 64u));
    ApplyNativePlayerVolume(iwram, playerIdx, restored);
}

void AudioSystem::SyncGuestAudio(const GuestIwramAccess& iwram, bool windowFocused) {
    if (!iwram.read8 || !iwram.read16 || !iwram.write8) return;

    const uint16_t pausedRaw = iwram.read16(Iwram::AUDIO_PAUSED);
    const int16_t currentSong = static_cast<int16_t>(iwram.read16(Iwram::CURRENT_SONG));
    const bool guestPaused = (pausedRaw != 0);
    m_guestPaused.store(guestPaused, std::memory_order_release);
    m_lastObservedSong.store(currentSong, std::memory_order_release);

    const int bgmPlayer = (currentSong >= 0 && currentSong < static_cast<int>(RomTables::MUS_COUNT))
        ? ResolveSongPlayer(currentSong)
        : 0;
    m_lastBgmPlayer.store(bgmPlayer, std::memory_order_release);

    // Read gMPlayVolume[p].current (+8 inside each 12-byte MusicPlayerVolume struct)
    uint16_t playerCurrentVol[Iwram::MPLAY_COUNT] = {};
    for (size_t p = 0; p < Iwram::MPLAY_COUNT; ++p) {
        const uint32_t volOff = Iwram::MPLAY_VOLUME +
            static_cast<uint32_t>(p * Iwram::MPLAY_VOLUME_SIZE) + 8u;
        uint16_t cur = iwram.read16(volOff);
        // Before first MPlayVolumeSet, StartSong writes 0xFF0; if 0 on an
        // untouched SFX player, treat untouched full scale as 0xFF0 when active.
        if (p != static_cast<size_t>(bgmPlayer) && cur == 0) {
            cur = 0x0FF0u;
        }
        playerCurrentVol[p] = cur;
    }

    const bool focusMuted = (!windowFocused && m_config.muteOnUnfocused);
    const float effectiveMaster = focusMuted ? 0.0f : m_config.masterVolume;

    // 1. Sync host replacement OST state (handles room changes & savestate loads)
    bool replacementPlaying = false;
    if (m_config.mode == aria::config::AudioMode::Replacement &&
        currentSong > 0 && currentSong < static_cast<int>(RomTables::MUS_COUNT)) {
        if (m_playingSongId != currentSong || !m_replacementActive.load(std::memory_order_acquire)) {
            StartReplacementSong(currentSong);
        }
        replacementPlaying = m_replacementActive.load(std::memory_order_acquire);
    } else if (m_replacementActive.load(std::memory_order_acquire)) {
        StopReplacementSong();
    }

    if (replacementPlaying) {
        // Mirror the game's own SONG_QUIET (Save/Warp rooms) / SONG_MUTE fades!
        const float guestFade = std::clamp(
            static_cast<float>(playerCurrentVol[bgmPlayer]) / 4080.0f, 0.0f, 1.0f);
        const float hostGain = guestPaused
            ? 0.0f
            : (effectiveMaster * m_config.musicVolume * guestFade);
        m_targetGain.store(hostGain, std::memory_order_release);
    } else {
        m_targetGain.store(0.0f, std::memory_order_release);
    }

    // 2. Apply independent native BGM / SFX gain scaling (or mute native BGM
    //    when replacement OST is active, preserving all GBA sound effects!)
    const bool needsBgmOverride = replacementPlaying ||
        focusMuted ||
        std::abs(effectiveMaster * m_config.musicVolume - 1.0f) > 0.005f;
    const bool needsSfxOverride = focusMuted ||
        std::abs(effectiveMaster * m_config.sfxVolume - 1.0f) > 0.005f;

    for (int p = 0; p < static_cast<int>(Iwram::MPLAY_COUNT); ++p) {
        const bool isBgm = (p == bgmPlayer);
        if (isBgm) {
            if (replacementPlaying) {
                ApplyNativePlayerVolume(iwram, p, 0);
                m_nativeVolumeModified[p] = true;
            } else if (needsBgmOverride) {
                const float baseVol = static_cast<float>(playerCurrentVol[p] >> 6);
                const uint8_t scaled = static_cast<uint8_t>(std::clamp(
                    std::lround(baseVol * effectiveMaster * m_config.musicVolume), 0l, 64l));
                ApplyNativePlayerVolume(iwram, p, scaled);
                m_nativeVolumeModified[p] = true;
            } else if (m_nativeVolumeModified[p]) {
                RestoreNativePlayerVolume(iwram, p, playerCurrentVol[p]);
                m_nativeVolumeModified[p] = false;
            }
        } else {
            if (needsSfxOverride) {
                const float baseVol = static_cast<float>(playerCurrentVol[p] >> 6);
                const uint8_t scaled = static_cast<uint8_t>(std::clamp(
                    std::lround(baseVol * effectiveMaster * m_config.sfxVolume), 0l, 64l));
                ApplyNativePlayerVolume(iwram, p, scaled);
                m_nativeVolumeModified[p] = true;
            } else if (m_nativeVolumeModified[p]) {
                RestoreNativePlayerVolume(iwram, p, playerCurrentVol[p]);
                m_nativeVolumeModified[p] = false;
            }
        }
    }
}

void AudioSystem::SyncGuestIwramBuffer(uint8_t* iwram, size_t iwramSize, bool windowFocused) {
    if (!iwram || iwramSize < 0x3000) return;
    GuestIwramAccess acc;
    acc.read8 = [iwram, iwramSize](uint32_t off) -> uint8_t {
        return (off < iwramSize) ? iwram[off] : 0;
    };
    acc.read16 = [iwram, iwramSize](uint32_t off) -> uint16_t {
        if (off + 2 > iwramSize) return 0;
        return ReadLE16(iwram + off);
    };
    acc.write8 = [iwram, iwramSize](uint32_t off, uint8_t v) {
        if (off < iwramSize) iwram[off] = v;
    };
    SyncGuestAudio(acc, windowFocused);
}

bool AudioSystem::RenderStereoS16(int16_t* dstInterleaved, size_t frameCount, uint32_t outputRate) {
    if (!dstInterleaved || frameCount == 0 || outputRate == 0) return false;

    std::lock_guard<std::mutex> lock(m_playMutex);
    if (!m_activeTrack || m_activeTrack->frameCount == 0) {
        std::memset(dstInterleaved, 0, frameCount * 2 * sizeof(int16_t));
        return false;
    }

    const DecodedPcmTrack& track = *m_activeTrack;
    const uint32_t nFrames = track.frameCount;
    const uint32_t loopStart = std::min(track.loopStart, nFrames > 0 ? nFrames - 1 : 0);
    const uint32_t loopEnd = (track.loopEnd > loopStart && track.loopEnd <= nFrames)
        ? track.loopEnd
        : nFrames;
    const double step = static_cast<double>(track.sampleRate) / static_cast<double>(outputRate);
    const float desiredGain = m_guestPaused.load(std::memory_order_acquire)
        ? 0.0f
        : (m_targetGain.load(std::memory_order_acquire) * track.gain);
    // ~20 ms ramp constant to eliminate clicks on pause/duck/volume changes
    const float rampStep = 1.0f / std::max(1.0f, static_cast<float>(outputRate) * 0.02f);

    bool producedNonZero = false;
    for (size_t i = 0; i < frameCount; ++i) {
        if (m_smoothedGain < desiredGain) {
            m_smoothedGain = std::min(desiredGain, m_smoothedGain + rampStep);
        } else if (m_smoothedGain > desiredGain) {
            m_smoothedGain = std::max(desiredGain, m_smoothedGain - rampStep);
        }

        if (m_playCursor >= static_cast<double>(nFrames)) {
            if (track.loop && loopEnd > loopStart) {
                const double span = static_cast<double>(loopEnd - loopStart);
                m_playCursor = static_cast<double>(loopStart) +
                    std::fmod(m_playCursor - static_cast<double>(loopStart), span);
            } else {
                dstInterleaved[i * 2 + 0] = 0;
                dstInterleaved[i * 2 + 1] = 0;
                continue;
            }
        }

        const int64_t idx1 = static_cast<int64_t>(m_playCursor);
        const float frac = static_cast<float>(m_playCursor - static_cast<double>(idx1));

        const uint32_t i0 = WrapSampleIndex(idx1 - 1, nFrames, track.loop, loopStart, loopEnd);
        const uint32_t i1 = WrapSampleIndex(idx1,     nFrames, track.loop, loopStart, loopEnd);
        const uint32_t i2 = WrapSampleIndex(idx1 + 1, nFrames, track.loop, loopStart, loopEnd);
        const uint32_t i3 = WrapSampleIndex(idx1 + 2, nFrames, track.loop, loopStart, loopEnd);

        const float l = CubicHermite(
            track.stereoSamples[i0 * 2 + 0], track.stereoSamples[i1 * 2 + 0],
            track.stereoSamples[i2 * 2 + 0], track.stereoSamples[i3 * 2 + 0], frac) * m_smoothedGain;
        const float r = CubicHermite(
            track.stereoSamples[i0 * 2 + 1], track.stereoSamples[i1 * 2 + 1],
            track.stereoSamples[i2 * 2 + 1], track.stereoSamples[i3 * 2 + 1], frac) * m_smoothedGain;

        const int32_t li = static_cast<int32_t>(std::lround(std::clamp(l, -1.0f, 1.0f) * 32767.0f));
        const int32_t ri = static_cast<int32_t>(std::lround(std::clamp(r, -1.0f, 1.0f) * 32767.0f));
        dstInterleaved[i * 2 + 0] = static_cast<int16_t>(std::clamp(li, -32768, 32767));
        dstInterleaved[i * 2 + 1] = static_cast<int16_t>(std::clamp(ri, -32768, 32767));
        if (li != 0 || ri != 0) producedNonZero = true;

        if (!m_guestPaused.load(std::memory_order_relaxed)) {
            m_playCursor += step;
            if (track.loop && loopEnd > loopStart && m_playCursor >= static_cast<double>(loopEnd)) {
                m_playCursor -= static_cast<double>(loopEnd - loopStart);
            }
        }
    }

    return producedNonZero;
}

AudioStatusSnapshot AudioSystem::GetStatusSnapshot() const {
    AudioStatusSnapshot snap;
    snap.mode = m_config.mode;
    snap.currentSongId = m_lastObservedSong.load(std::memory_order_acquire);
    snap.bgmPlayerIndex = m_lastBgmPlayer.load(std::memory_order_acquire);
    snap.guestPaused = m_guestPaused.load(std::memory_order_acquire);
    snap.replacementPlaying = m_replacementActive.load(std::memory_order_acquire);
    snap.compressedAudioEnabled = m_config.enableCompressedAudio;
    {
        std::lock_guard<std::mutex> lock(m_catalogMutex);
        snap.activePackName = m_loadedPackName;
        snap.loadedPackTrackCount = std::max(m_packEntries.size(), m_decodedCache.size());
    }
    {
        std::lock_guard<std::mutex> lock(m_playMutex);
        if (m_activeTrack) {
            snap.activeTrackCodec = m_activeTrack->codec;
        }
    }
    if (const auto* meta = GetTrackMetadata(snap.currentSongId)) {
        snap.activeTrackTitle = meta->displayName;
    }
    return snap;
}

void AudioSystem::Reset() {
    StopReplacementSong();
    m_guestPaused.store(false, std::memory_order_release);
    m_lastObservedSong.store(-1, std::memory_order_release);
    m_lastBgmPlayer.store(0, std::memory_order_release);
    for (bool& mod : m_nativeVolumeModified) mod = false;
}

} // namespace aria::audio
