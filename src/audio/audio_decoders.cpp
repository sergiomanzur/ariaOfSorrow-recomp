#include "audio/audio_system.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wtype-limits"
#if !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
#endif
#pragma GCC diagnostic ignored "-Wshadow"
#endif

#define DR_FLAC_IMPLEMENTATION
#define DR_FLAC_NO_STDIO
#include "third_party/audio/dr_flac.h"

#define STB_VORBIS_NO_STDIO
#define STB_VORBIS_NO_PUSHDATA_API
#include "third_party/audio/stb_vorbis.c"

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

namespace aria::audio {
namespace {

struct VorbisLoopTags {
    bool hasStart = false;
    bool hasEnd = false;
    bool hasLength = false;
    uint32_t loopStart = 0;
    uint32_t loopEnd = 0;
    uint32_t loopLength = 0;
};

void ParseVorbisCommentEntry(const char* comment, uint32_t len, VorbisLoopTags& tags) {
    if (!comment || len == 0) return;
    std::string s(comment, len);
    const auto eq = s.find('=');
    if (eq == std::string::npos || eq == 0 || eq + 1 >= s.size()) return;

    std::string key = s.substr(0, eq);
    for (char& ch : key) {
        ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    }
    const std::string valStr = s.substr(eq + 1);
    uint32_t val = 0;
    try {
        size_t idx = 0;
        unsigned long parsed = std::stoul(valStr, &idx, 10);
        if (idx == 0) return;
        val = static_cast<uint32_t>(parsed);
    } catch (...) {
        return;
    }

    if (key == "LOOPSTART" || key == "LOOP_START") {
        tags.hasStart = true;
        tags.loopStart = val;
    } else if (key == "LOOPEND" || key == "LOOP_END") {
        tags.hasEnd = true;
        tags.loopEnd = val;
    } else if (key == "LOOPLENGTH" || key == "LOOP_LENGTH") {
        tags.hasLength = true;
        tags.loopLength = val;
    }
}

void ApplyVorbisLoopTags(const VorbisLoopTags& tags, DecodedPcmTrack& track) {
    if (tags.hasStart && tags.loopStart < track.frameCount) {
        track.loopStart = tags.loopStart;
        if (tags.hasEnd && tags.loopEnd > track.loopStart && tags.loopEnd <= track.frameCount) {
            track.loopEnd = tags.loopEnd;
        } else if (tags.hasLength && tags.loopLength > 0 &&
                   static_cast<uint64_t>(track.loopStart) + tags.loopLength <= track.frameCount) {
            track.loopEnd = track.loopStart + tags.loopLength;
        } else {
            track.loopEnd = track.frameCount;
        }
        track.loop = true;
    } else {
        track.loopStart = 0;
        track.loopEnd = track.frameCount;
    }
}

bool ReadFileBytes(const std::string& path, std::vector<uint8_t>& out) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f.is_open()) return false;
    const std::streamsize sz = f.tellg();
    if (sz <= 0 || sz > 256 * 1024 * 1024) return false;
    f.seekg(0, std::ios::beg);
    out.resize(static_cast<size_t>(sz));
    return static_cast<bool>(f.read(reinterpret_cast<char*>(out.data()), sz));
}

void FlacMetadataCallback(void* pUserData, drflac_metadata* pMetadata) {
    if (!pUserData || !pMetadata) return;
    if (pMetadata->type != DRFLAC_METADATA_BLOCK_TYPE_VORBIS_COMMENT) return;
    auto* tags = static_cast<VorbisLoopTags*>(pUserData);
    drflac_vorbis_comment_iterator it;
    drflac_init_vorbis_comment_iterator(
        &it,
        pMetadata->data.vorbis_comment.commentCount,
        pMetadata->data.vorbis_comment.pComments);
    drflac_uint32 commentLen = 0;
    const char* comment = nullptr;
    while ((comment = drflac_next_vorbis_comment(&it, &commentLen)) != nullptr) {
        ParseVorbisCommentEntry(comment, commentLen, *tags);
    }
}

} // namespace

bool AudioSystem::DecodeOggBytes(const uint8_t* data, size_t size, DecodedPcmTrack& outTrack) {
    outTrack = DecodedPcmTrack{};
    if (!data || size < 32) return false;
    if (std::memcmp(data, "OggS", 4) != 0) return false;

    int err = 0;
    stb_vorbis* vorbis = stb_vorbis_open_memory(data, static_cast<int>(size), &err, nullptr);
    if (!vorbis) return false;

    const stb_vorbis_info info = stb_vorbis_get_info(vorbis);
    if ((info.channels != 1 && info.channels != 2) ||
        info.sample_rate < 4000 || info.sample_rate > 192000) {
        stb_vorbis_close(vorbis);
        return false;
    }

    VorbisLoopTags tags;
    const stb_vorbis_comment comment = stb_vorbis_get_comment(vorbis);
    for (int i = 0; i < comment.comment_list_length; ++i) {
        if (comment.comment_list && comment.comment_list[i]) {
            const char* c = comment.comment_list[i];
            ParseVorbisCommentEntry(c, static_cast<uint32_t>(std::strlen(c)), tags);
        }
    }

    const unsigned int expectedFrames = stb_vorbis_stream_length_in_samples(vorbis);
    std::vector<float> stereo;
    if (expectedFrames > 0) {
        stereo.reserve(static_cast<size_t>(expectedFrames) * 2);
    }

    constexpr int kChunkFrames = 4096;
    std::vector<float> chunk(static_cast<size_t>(kChunkFrames) * 2, 0.0f);
    for (;;) {
        const int decoded = stb_vorbis_get_samples_float_interleaved(
            vorbis, 2, chunk.data(), kChunkFrames * 2);
        if (decoded <= 0) break;
        const size_t sampleCount = static_cast<size_t>(decoded) * 2;
        if (info.channels == 1) {
            // stb_vorbis fills only ch0 or duplicates depending on version; ensure mono mirrored safely.
            for (int f = 0; f < decoded; ++f) {
                const float s = std::clamp(chunk[f * 2], -1.0f, 1.0f);
                stereo.push_back(s);
                stereo.push_back(s);
            }
        } else {
            for (size_t i = 0; i < sampleCount; ++i) {
                stereo.push_back(std::clamp(chunk[i], -1.0f, 1.0f));
            }
        }
    }
    stb_vorbis_close(vorbis);

    if (stereo.size() < 2) return false;
    outTrack.sampleRate = info.sample_rate;
    outTrack.frameCount = static_cast<uint32_t>(stereo.size() / 2);
    outTrack.codec = "OGG";
    outTrack.stereoSamples = std::move(stereo);
    ApplyVorbisLoopTags(tags, outTrack);
    return true;
}

bool AudioSystem::DecodeOggFile(const std::string& path, DecodedPcmTrack& outTrack) {
    std::vector<uint8_t> bytes;
    if (!ReadFileBytes(path, bytes)) return false;
    return DecodeOggBytes(bytes.data(), bytes.size(), outTrack);
}

bool AudioSystem::DecodeFlacBytes(const uint8_t* data, size_t size, DecodedPcmTrack& outTrack) {
    outTrack = DecodedPcmTrack{};
    if (!data || size < 16) return false;
    if (std::memcmp(data, "fLaC", 4) != 0) return false;

    VorbisLoopTags tags;
    drflac* flac = drflac_open_memory_with_metadata(data, size, FlacMetadataCallback, &tags, nullptr);
    if (!flac) return false;

    if ((flac->channels != 1 && flac->channels != 2) ||
        flac->sampleRate < 4000 || flac->sampleRate > 192000) {
        drflac_close(flac);
        return false;
    }

    std::vector<float> stereo;
    if (flac->totalPCMFrameCount > 0 && flac->totalPCMFrameCount < 100000000ULL) {
        stereo.reserve(static_cast<size_t>(flac->totalPCMFrameCount) * 2);
    }

    constexpr drflac_uint64 kChunkFrames = 4096;
    std::vector<float> chunk(static_cast<size_t>(kChunkFrames) * flac->channels, 0.0f);
    for (;;) {
        const drflac_uint64 framesRead = drflac_read_pcm_frames_f32(flac, kChunkFrames, chunk.data());
        if (framesRead == 0) break;
        if (flac->channels == 1) {
            for (drflac_uint64 f = 0; f < framesRead; ++f) {
                const float s = std::clamp(chunk[static_cast<size_t>(f)], -1.0f, 1.0f);
                stereo.push_back(s);
                stereo.push_back(s);
            }
        } else {
            for (drflac_uint64 f = 0; f < framesRead; ++f) {
                const size_t base = static_cast<size_t>(f) * 2;
                stereo.push_back(std::clamp(chunk[base + 0], -1.0f, 1.0f));
                stereo.push_back(std::clamp(chunk[base + 1], -1.0f, 1.0f));
            }
        }
    }

    const uint32_t sampleRate = flac->sampleRate;
    drflac_close(flac);

    if (stereo.size() < 2) return false;
    outTrack.sampleRate = sampleRate;
    outTrack.frameCount = static_cast<uint32_t>(stereo.size() / 2);
    outTrack.codec = "FLAC";
    outTrack.stereoSamples = std::move(stereo);
    ApplyVorbisLoopTags(tags, outTrack);
    return true;
}

bool AudioSystem::DecodeFlacFile(const std::string& path, DecodedPcmTrack& outTrack) {
    std::vector<uint8_t> bytes;
    if (!ReadFileBytes(path, bytes)) return false;
    return DecodeFlacBytes(bytes.data(), bytes.size(), outTrack);
}

bool AudioSystem::DecodeAudioFile(const std::string& path,
                                  DecodedPcmTrack& outTrack,
                                  bool allowCompressed) {
    std::vector<uint8_t> bytes;
    if (!ReadFileBytes(path, bytes) || bytes.size() < 12) return false;

    if (std::memcmp(bytes.data(), "RIFF", 4) == 0 && std::memcmp(bytes.data() + 8, "WAVE", 4) == 0) {
        if (DecodeWavBytes(bytes.data(), bytes.size(), outTrack)) {
            outTrack.codec = "WAV";
            return true;
        }
        return false;
    }
    if (allowCompressed && std::memcmp(bytes.data(), "fLaC", 4) == 0) {
        return DecodeFlacBytes(bytes.data(), bytes.size(), outTrack);
    }
    if (allowCompressed && std::memcmp(bytes.data(), "OggS", 4) == 0) {
        return DecodeOggBytes(bytes.data(), bytes.size(), outTrack);
    }
    return false;
}

} // namespace aria::audio
