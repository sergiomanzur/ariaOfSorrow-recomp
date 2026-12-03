#undef NDEBUG
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <vector>

#include "audio/audio_system.hpp"
#include "symbols/cvaos_symbols.hpp"

using namespace aria::audio;
using namespace aria::symbols::cvaos_us;

namespace {

void PushU16(std::vector<uint8_t>& buf, uint16_t v) {
    buf.push_back(static_cast<uint8_t>(v & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
}

void PushU32(std::vector<uint8_t>& buf, uint32_t v) {
    buf.push_back(static_cast<uint8_t>(v & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
}

void PushTag(std::vector<uint8_t>& buf, const char tag[4]) {
    buf.insert(buf.end(), tag, tag + 4);
}

// Build a valid stereo 16-bit PCM WAV with an optional `smpl` loop chunk.
std::vector<uint8_t> BuildTestWav16(uint32_t sampleRate, uint32_t frames,
                                    bool withSmplLoop = false,
                                    uint32_t loopStart = 0, uint32_t loopEndIncl = 0) {
    std::vector<uint8_t> dataChunk;
    for (uint32_t i = 0; i < frames; ++i) {
        const float phase = static_cast<float>(i) * 0.05f;
        const int16_t l = static_cast<int16_t>(std::sin(phase) * 20000.0f);
        const int16_t r = static_cast<int16_t>(std::cos(phase) * 20000.0f);
        PushU16(dataChunk, static_cast<uint16_t>(l));
        PushU16(dataChunk, static_cast<uint16_t>(r));
    }

    std::vector<uint8_t> smplChunk;
    if (withSmplLoop) {
        for (int i = 0; i < 7; ++i) PushU32(smplChunk, 0); // header fields
        PushU32(smplChunk, 1); // cSampleLoops = 1
        PushU32(smplChunk, 0); // cbSamplerData = 0
        // Loop record (24 bytes): id, type, start, end(inclusive), fraction, playCount
        PushU32(smplChunk, 0);
        PushU32(smplChunk, 0);
        PushU32(smplChunk, loopStart);
        PushU32(smplChunk, loopEndIncl);
        PushU32(smplChunk, 0);
        PushU32(smplChunk, 0);
    }

    std::vector<uint8_t> wav;
    PushTag(wav, "RIFF");
    const uint32_t riffSize = static_cast<uint32_t>(
        4 + (8 + 16) + (8 + dataChunk.size()) + (withSmplLoop ? (8 + smplChunk.size()) : 0));
    PushU32(wav, riffSize);
    PushTag(wav, "WAVE");

    PushTag(wav, "fmt ");
    PushU32(wav, 16);
    PushU16(wav, 1);  // PCM
    PushU16(wav, 2);  // Stereo
    PushU32(wav, sampleRate);
    PushU32(wav, sampleRate * 4);
    PushU16(wav, 4);
    PushU16(wav, 16);

    PushTag(wav, "data");
    PushU32(wav, static_cast<uint32_t>(dataChunk.size()));
    wav.insert(wav.end(), dataChunk.begin(), dataChunk.end());

    if (withSmplLoop) {
        PushTag(wav, "smpl");
        PushU32(wav, static_cast<uint32_t>(smplChunk.size()));
        wav.insert(wav.end(), smplChunk.begin(), smplChunk.end());
    }
    return wav;
}

void WriteLE16(uint8_t* p, uint16_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFF);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFF);
}

void TestTrackCatalogAndPlayers() {
    assert(AudioSystem::GetTrackCatalogCount() == RomTables::MUS_COUNT);
    const auto* corridor = AudioSystem::GetTrackMetadata(2);
    assert(corridor != nullptr);
    assert(std::string(corridor->slug) == "ruined_castle_corridor");
    assert(corridor->defaultLoop == true);

    const auto* gameOver = AudioSystem::GetTrackMetadata(15);
    assert(gameOver != nullptr && gameOver->defaultLoop == false);
    assert(AudioSystem::GetTrackMetadata(-1) == nullptr);
    assert(AudioSystem::GetTrackMetadata(999) == nullptr);

    AudioSystem sys;
    assert(sys.ResolveSongPlayer(2) == 0);
    assert(sys.ResolveSongPlayer(23) == 1); // MUS_PREMONITION_2 uses Player 1
    std::cout << "[PASS] TestTrackCatalogAndPlayers\n";
}

void TestWavDecoderAndSmplLoop() {
    auto wavBytes = BuildTestWav16(44100, 1024, true, 128, 895);
    DecodedPcmTrack track;
    assert(AudioSystem::DecodeWavBytes(wavBytes.data(), wavBytes.size(), track));
    assert(track.sampleRate == 44100);
    assert(track.frameCount == 1024);
    assert(track.stereoSamples.size() == 2048);
    assert(track.loop == true);
    assert(track.loopStart == 128);
    assert(track.loopEnd == 896); // smpl end is inclusive -> +1

    // Reject garbage bytes cleanly
    uint8_t bad[16] = {0};
    assert(!AudioSystem::DecodeWavBytes(bad, sizeof(bad), track));
    std::cout << "[PASS] TestWavDecoderAndSmplLoop\n";
}

void TestPackDiscoveryAndManifest() {
    namespace fs = std::filesystem;
    const fs::path tmpRoot = fs::temp_directory_path() / "aria_audio_pack_test";
    const fs::path packDir = tmpRoot / "music" / "test_ost";
    std::error_code ec;
    fs::remove_all(tmpRoot, ec);
    fs::create_directories(packDir, ec);

    // 1. Auto-discovered track by canonical slug filename (ID 2)
    auto wav2 = BuildTestWav16(48000, 600);
    {
        std::ofstream f(packDir / "02_ruined_castle_corridor.wav", std::ios::binary);
        f.write(reinterpret_cast<const char*>(wav2.data()), static_cast<std::streamsize>(wav2.size()));
    }
    // 2. Manifest-mapped custom track (ID 8 = Chapel) with explicit loop + gain
    auto wav8 = BuildTestWav16(44100, 800);
    {
        std::ofstream f(packDir / "custom_chapel.wav", std::ios::binary);
        f.write(reinterpret_cast<const char*>(wav8.data()), static_cast<std::streamsize>(wav8.size()));
    }
    {
        std::ofstream mf(packDir / "pack.ini");
        mf << "[Tracks]\n";
        mf << "8 = custom_chapel.wav, 100, 700, 0.75\n";
    }

    AudioSystem sys;
    sys.SetSearchDirs({tmpRoot.string()});
    const size_t found = sys.LoadMusicPack("test_ost");
    assert(found == 2);

    aria::config::AudioConfig cfg;
    cfg.mode = aria::config::AudioMode::Replacement;
    cfg.masterVolume = 1.0f;
    cfg.musicVolume = 1.0f;
    cfg.sfxVolume = 1.0f;
    cfg.replacementMusicPack = "test_ost";
    sys.SetConfig(cfg);

    // Trigger song 8 via IWRAM state and verify stereo cubic rendering produces audio
    std::vector<uint8_t> iwram(0x4000, 0);
    WriteLE16(iwram.data() + Iwram::CURRENT_SONG, 8);
    WriteLE16(iwram.data() + Iwram::MPLAY_VOLUME + 8, 0x0FF0); // 100% guest fade
    iwram[Iwram::MPLAY_TRACK_0 + Iwram::MP2K_TRACK_STATUS] = Iwram::MPT_FLG_EXIST;
    iwram[Iwram::MPLAY_TRACK_0 + Iwram::MP2K_TRACK_VOL_PUB] = 63;
    iwram[Iwram::MPLAY_TRACK_2 + Iwram::MP2K_TRACK_STATUS] = Iwram::MPT_FLG_EXIST;
    iwram[Iwram::MPLAY_TRACK_2 + Iwram::MP2K_TRACK_VOL_PUB] = 63;

    sys.SyncGuestIwramBuffer(iwram.data(), iwram.size(), true);
    assert(sys.IsReplacementAudioActive() == true);

    // Native BGM player 0 must be muted (volPublic = 0 + VOLCHG), while SFX player 2 stays 63!
    assert(iwram[Iwram::MPLAY_TRACK_0 + Iwram::MP2K_TRACK_VOL_PUB] == 0);
    assert((iwram[Iwram::MPLAY_TRACK_0 + Iwram::MP2K_TRACK_STATUS] & Iwram::MPT_FLG_VOLCHG) == Iwram::MPT_FLG_VOLCHG);
    assert(iwram[Iwram::MPLAY_TRACK_2 + Iwram::MP2K_TRACK_VOL_PUB] == 63);

    std::vector<int16_t> out(2048 * 2, 0);
    const bool produced = sys.RenderStereoS16(out.data(), 2048, 48000);
    assert(produced == true);

    // Switch back to Authentic 100% -> native BGM player 0 must restore to 63!
    cfg.mode = aria::config::AudioMode::Authentic;
    sys.SetConfig(cfg);
    sys.SyncGuestIwramBuffer(iwram.data(), iwram.size(), true);
    assert(sys.IsReplacementAudioActive() == false);
    assert(iwram[Iwram::MPLAY_TRACK_0 + Iwram::MP2K_TRACK_VOL_PUB] == 63);

    fs::remove_all(tmpRoot, ec);
    std::cout << "[PASS] TestPackDiscoveryAndManifest\n";
}

void TestIndependentBgmSfxMixerAndFaithfulZeroTouch() {
    AudioSystem sys;
    std::vector<uint8_t> iwram(0x4000, 0);
    WriteLE16(iwram.data() + Iwram::CURRENT_SONG, 2); // Player 0 BGM
    WriteLE16(iwram.data() + Iwram::MPLAY_VOLUME + 8, 0x0FF0);
    iwram[Iwram::MPLAY_TRACK_0 + Iwram::MP2K_TRACK_STATUS] = Iwram::MPT_FLG_EXIST;
    iwram[Iwram::MPLAY_TRACK_0 + Iwram::MP2K_TRACK_VOL_PUB] = 50;
    iwram[Iwram::MPLAY_TRACK_3 + Iwram::MP2K_TRACK_STATUS] = Iwram::MPT_FLG_EXIST;
    iwram[Iwram::MPLAY_TRACK_3 + Iwram::MP2K_TRACK_VOL_PUB] = 60;

    // 1. Faithful Authentic 100%/100%/100% must NOT touch guest MP2K volumes!
    aria::config::AudioConfig cfg;
    cfg.mode = aria::config::AudioMode::Authentic;
    cfg.masterVolume = 1.0f;
    cfg.musicVolume = 1.0f;
    cfg.sfxVolume = 1.0f;
    sys.SetConfig(cfg);
    sys.SyncGuestIwramBuffer(iwram.data(), iwram.size(), true);
    assert(iwram[Iwram::MPLAY_TRACK_0 + Iwram::MP2K_TRACK_VOL_PUB] == 50);
    assert(iwram[Iwram::MPLAY_TRACK_3 + Iwram::MP2K_TRACK_VOL_PUB] == 60);

    // 2. Independent BGM=50%, SFX=25% scales Player 0 and Player 3 separately
    cfg.musicVolume = 0.5f;
    cfg.sfxVolume = 0.25f;
    sys.SetConfig(cfg);
    sys.SyncGuestIwramBuffer(iwram.data(), iwram.size(), true);
    assert(iwram[Iwram::MPLAY_TRACK_0 + Iwram::MP2K_TRACK_VOL_PUB] == 32); // round(63 * 0.5)
    assert(iwram[Iwram::MPLAY_TRACK_3 + Iwram::MP2K_TRACK_VOL_PUB] == 16); // round(63 * 0.25)

    // 3. Mute on unfocused mutes both cleanly
    cfg.muteOnUnfocused = true;
    sys.SetConfig(cfg);
    sys.SyncGuestIwramBuffer(iwram.data(), iwram.size(), false);
    assert(iwram[Iwram::MPLAY_TRACK_0 + Iwram::MP2K_TRACK_VOL_PUB] == 0);
    assert(iwram[Iwram::MPLAY_TRACK_3 + Iwram::MP2K_TRACK_VOL_PUB] == 0);

    std::cout << "[PASS] TestIndependentBgmSfxMixerAndFaithfulZeroTouch\n";
}

// Build a valid minimal mono 16-bit 48 kHz FLAC stream (16 verbatim samples)
// with VORBIS_COMMENT LOOPSTART=4 and LOOPLENGTH=8 to test dr_flac + loop tags.
std::vector<uint8_t> BuildMinimalFlac(uint32_t loopStart, uint32_t loopLen) {
    auto crc8 = [](const uint8_t* data, size_t len) -> uint8_t {
        uint8_t c = 0;
        for (size_t i = 0; i < len; ++i) {
            c ^= data[i];
            for (int b = 0; b < 8; ++b) {
                c = (c & 0x80u) ? static_cast<uint8_t>((c << 1) ^ 0x07u) : static_cast<uint8_t>(c << 1);
            }
        }
        return c;
    };
    auto crc16 = [](const uint8_t* data, size_t len) -> uint16_t {
        uint16_t c = 0;
        for (size_t i = 0; i < len; ++i) {
            c ^= static_cast<uint16_t>(data[i]) << 8;
            for (int b = 0; b < 8; ++b) {
                c = (c & 0x8000u) ? static_cast<uint16_t>((c << 1) ^ 0x8005u) : static_cast<uint16_t>(c << 1);
            }
        }
        return c;
    };
    auto pushU32LE = [](std::vector<uint8_t>& v, uint32_t x) {
        v.push_back(static_cast<uint8_t>(x & 0xFFu));
        v.push_back(static_cast<uint8_t>((x >> 8) & 0xFFu));
        v.push_back(static_cast<uint8_t>((x >> 16) & 0xFFu));
        v.push_back(static_cast<uint8_t>((x >> 24) & 0xFFu));
    };

    std::vector<uint8_t> out = {'f', 'L', 'a', 'C'};

    // Metadata block 0: STREAMINFO (not last -> type 0x00, len 34)
    out.push_back(0x00);
    out.push_back(0x00); out.push_back(0x00); out.push_back(34);
    uint8_t si[34]{};
    // minBlockSize = 16, maxBlockSize = 16
    si[0] = 0x00; si[1] = 16;
    si[2] = 0x00; si[3] = 16;
    // sampleRate = 48000 (0x0BB80) in top 20 bits of si[10..12], channels=1 (000), bps=16 (01111), totalSamples=16
    const uint64_t packed = (48000ULL << 44) | (0ULL << 41) | (15ULL << 36) | 16ULL;
    for (int i = 0; i < 8; ++i) {
        si[10 + i] = static_cast<uint8_t>((packed >> (56 - i * 8)) & 0xFFu);
    }
    out.insert(out.end(), si, si + 34);

    // Metadata block 1: VORBIS_COMMENT (last -> 0x80 | 4 = 0x84)
    std::vector<uint8_t> vc;
    const std::string vendor = "AriaTest";
    const std::string c1 = "LOOPSTART=" + std::to_string(loopStart);
    const std::string c2 = "LOOPLENGTH=" + std::to_string(loopLen);
    pushU32LE(vc, static_cast<uint32_t>(vendor.size()));
    vc.insert(vc.end(), vendor.begin(), vendor.end());
    pushU32LE(vc, 2);
    pushU32LE(vc, static_cast<uint32_t>(c1.size()));
    vc.insert(vc.end(), c1.begin(), c1.end());
    pushU32LE(vc, static_cast<uint32_t>(c2.size()));
    vc.insert(vc.end(), c2.begin(), c2.end());

    out.push_back(0x84);
    out.push_back(static_cast<uint8_t>((vc.size() >> 16) & 0xFFu));
    out.push_back(static_cast<uint8_t>((vc.size() >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>(vc.size() & 0xFFu));
    out.insert(out.end(), vc.begin(), vc.end());

    // Frame 0: sync 0xFFF8 (fixed block size), blocksize=0110 (8-bit N-1 at end), rate=1010 (48kHz),
    // ch=0000 (mono), bps=100 (16-bit), frameNumber=0x00, blockSizeMinus1=15
    std::vector<uint8_t> frame;
    frame.push_back(0xFF);
    frame.push_back(0xF8);
    frame.push_back(0x6A); // blocksize code 6 (read 8-bit) | sample rate code 10 (48 kHz)
    frame.push_back(0x08); // channel 0 (mono) | sample size code 4 (16-bit) | 0
    frame.push_back(0x00); // UTF-8 frame number 0
    frame.push_back(15);   // blockSize - 1 = 15 (16 samples)
    frame.push_back(crc8(frame.data(), frame.size()));

    // Subframe 0: verbatim (0 | 000001 | 0 => 0x02), followed by 16 big-endian S16 samples
    frame.push_back(0x02);
    for (int i = 0; i < 16; ++i) {
        const int16_t s = static_cast<int16_t>(i * 1000);
        frame.push_back(static_cast<uint8_t>((s >> 8) & 0xFF));
        frame.push_back(static_cast<uint8_t>(s & 0xFF));
    }
    const uint16_t fCrc = crc16(frame.data(), frame.size());
    frame.push_back(static_cast<uint8_t>((fCrc >> 8) & 0xFF));
    frame.push_back(static_cast<uint8_t>(fCrc & 0xFF));
    out.insert(out.end(), frame.begin(), frame.end());
    return out;
}

void TestFlacAndOggDecodersAndToggle() {
    const auto flacBytes = BuildMinimalFlac(4, 8);
    DecodedPcmTrack track;
    assert(AudioSystem::DecodeFlacBytes(flacBytes.data(), flacBytes.size(), track));
    assert(track.codec == "FLAC");
    assert(track.sampleRate == 48000);
    assert(track.frameCount == 16);
    assert(track.loop == true);
    assert(track.loopStart == 4);
    assert(track.loopEnd == 12); // 4 + 8
    assert(track.stereoSamples.size() == 32);
    // Sample 10 should be 10000 / 32768 ~= 0.305176
    assert(std::fabs(track.stereoSamples[10 * 2] - (10000.0f / 32768.0f)) < 0.001f);

    // Malformed OGG rejected cleanly without crash
    const uint8_t junk[40] = {'O', 'g', 'g', 'S', 0, 1, 2, 3};
    DecodedPcmTrack badOgg;
    assert(!AudioSystem::DecodeOggBytes(junk, sizeof(junk), badOgg));

    // Toggle enableCompressedAudio: pack with only .flac should index when ON, skip when OFF
    namespace fs = std::filesystem;
    const fs::path packDir = fs::temp_directory_path() / "aria_test_flac_pack";
    std::error_code ec;
    fs::remove_all(packDir, ec);
    fs::create_directories(packDir, ec);
    {
        std::ofstream f(packDir / "02_ruined_castle_corridor.flac", std::ios::binary);
        f.write(reinterpret_cast<const char*>(flacBytes.data()), static_cast<std::streamsize>(flacBytes.size()));
    }

    AudioSystem sys;
    aria::config::AudioConfig cfg;
    cfg.mode = aria::config::AudioMode::Replacement;
    cfg.enableCompressedAudio = false;
    cfg.replacementMusicPack = packDir.string();
    sys.SetConfig(cfg);
    assert(sys.GetIndexedTrackCount() == 0);

    cfg.enableCompressedAudio = true;
    sys.SetConfig(cfg);
    assert(sys.GetIndexedTrackCount() == 1);

    fs::remove_all(packDir, ec);
    std::cout << "[PASS] TestFlacAndOggDecodersAndToggle\n";
}

} // namespace

int main() {
    std::cout << "--- Running AudioSystem (P8) Unit Tests ---\n";
    TestTrackCatalogAndPlayers();
    TestWavDecoderAndSmplLoop();
    TestPackDiscoveryAndManifest();
    TestIndependentBgmSfxMixerAndFaithfulZeroTouch();
    TestFlacAndOggDecodersAndToggle();
    std::cout << "--- All AudioSystem Tests Passed! ---\n";
    return 0;
}
