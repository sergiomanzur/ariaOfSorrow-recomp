#include "state/save_state_browser.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <sstream>

#include "gameplay/achievement_system.hpp"
#include "symbols/cvaos_symbols.hpp"

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include "third_party/recomp-ui/src/third_party/stb_image.h"

#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "third_party/recomp-ui/src/third_party/stb_image_write.h"

namespace aria::state {
namespace {

using namespace aria::symbols::cvaos_us;

template <typename T>
T ReadLe(const uint8_t* p) {
    T v{};
    std::memcpy(&v, p, sizeof(v));
    return v;
}

int64_t FileMtimeTicks(const std::filesystem::path& p) {
    std::error_code ec;
    const auto ft = std::filesystem::last_write_time(p, ec);
    if (ec) return 0;
    return static_cast<int64_t>(ft.time_since_epoch().count());
}

std::string ExtractJsonString(const std::string& text, const std::string& key) {
    const std::string needle = "\"" + key + "\"";
    const size_t pos = text.find(needle);
    if (pos == std::string::npos) return "";
    const size_t colon = text.find(':', pos + needle.size());
    if (colon == std::string::npos) return "";
    const size_t q1 = text.find('"', colon + 1);
    if (q1 == std::string::npos) return "";
    std::string out;
    for (size_t i = q1 + 1; i < text.size(); ++i) {
        if (text[i] == '\\' && i + 1 < text.size()) {
            out.push_back(text[++i]);
        } else if (text[i] == '"') {
            return out;
        } else {
            out.push_back(text[i]);
        }
    }
    return out;
}

int64_t ExtractJsonInt(const std::string& text, const std::string& key, int64_t def = 0) {
    const std::string needle = "\"" + key + "\"";
    const size_t pos = text.find(needle);
    if (pos == std::string::npos) return def;
    const size_t colon = text.find(':', pos + needle.size());
    if (colon == std::string::npos) return def;
    size_t i = colon + 1;
    while (i < text.size() && (text[i] == ' ' || text[i] == '\t')) ++i;
    if (i >= text.size()) return def;
    char* end = nullptr;
    const long long val = std::strtoll(text.c_str() + i, &end, 10);
    return (end != text.c_str() + i) ? static_cast<int64_t>(val) : def;
}

bool ExtractJsonBool(const std::string& text, const std::string& key, bool def = false) {
    const std::string needle = "\"" + key + "\"";
    const size_t pos = text.find(needle);
    if (pos == std::string::npos) return def;
    const size_t colon = text.find(':', pos + needle.size());
    if (colon == std::string::npos) return def;
    size_t i = colon + 1;
    while (i < text.size() && (text[i] == ' ' || text[i] == '\t')) ++i;
    if (text.compare(i, 4, "true") == 0) return true;
    if (text.compare(i, 5, "false") == 0) return false;
    return def;
}

} // namespace

SaveStateBrowser& SaveStateBrowser::Get() {
    static SaveStateBrowser instance;
    return instance;
}

const char* SaveStateBrowser::AreaName(uint8_t areaId) {
    switch (areaId) {
        case 0:  return "Castle Corridor";
        case 1:  return "Chapel";
        case 2:  return "Study";
        case 3:  return "Dance Hall";
        case 4:  return "Inner Quarters";
        case 5:  return "Floating Garden";
        case 6:  return "Clock Tower";
        case 7:  return "Underground Reservoir";
        case 8:  return "The Arena";
        case 9:  return "Top Floor";
        case 10: return "Forbidden Area";
        case 11: return "Chaotic Realm";
        case 12: return "Underground Cemetery";
        default: return "Unknown Area";
    }
}

std::string SaveStateBrowser::FormatPlaytime(uint32_t frames) {
    const uint32_t totalSec = frames / 60u;
    const uint32_t hours = totalSec / 3600u;
    const uint32_t mins = (totalSec % 3600u) / 60u;
    const uint32_t secs = totalSec % 60u;
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%02u:%02u:%02u", hours, mins, secs);
    return buf;
}

std::string SaveStateBrowser::EscapeJson(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        if (c == '"' || c == '\\') out.push_back('\\');
        if (static_cast<unsigned char>(c) >= 0x20) out.push_back(c);
    }
    return out;
}

std::string SaveStateBrowser::CurrentUtcTimestamp() {
    const std::time_t now = std::time(nullptr);
    std::tm tmBuf{};
#if defined(_WIN32)
    gmtime_s(&tmBuf, &now);
#else
    gmtime_r(&now, &tmBuf);
#endif
    char buf[32]{};
    std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S UTC", &tmBuf);
    return buf;
}

void SaveStateBrowser::SetRomPath(const std::filesystem::path& romPath) {
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_romPath = romPath;
        for (int i = 0; i < kSlotCount; ++i) {
            m_slots[i] = SaveSlotMetadata{};
            m_slots[i].slot = i + 1;
            m_thumbs[i] = SaveSlotThumbnailRgba{};
            m_observedMtimes[i] = 0;
        }
    }
    RefreshSlots();
}

void SaveStateBrowser::SetGenerateThumbnails(bool enabled) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_generateThumbnails = enabled;
}

bool SaveStateBrowser::IsGenerateThumbnailsEnabled() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_generateThumbnails;
}

std::filesystem::path SaveStateBrowser::GetStatePath(int slot) const {
    if (slot < 1 || slot > kSlotCount || m_romPath.empty()) return {};
    std::filesystem::path p = m_romPath;
    p.replace_extension(".state" + std::to_string(slot));
    return p;
}

std::filesystem::path SaveStateBrowser::GetMetaPath(int slot) const {
    const auto sp = GetStatePath(slot);
    if (sp.empty()) return {};
    return std::filesystem::path(sp.string() + ".meta.json");
}

std::filesystem::path SaveStateBrowser::GetThumbnailPath(int slot) const {
    const auto sp = GetStatePath(slot);
    if (sp.empty()) return {};
    return std::filesystem::path(sp.string() + ".png");
}

void SaveStateBrowser::CaptureLiveFramebuffer(const uint8_t* rgb888, int width, int height) {
    if (!rgb888 || width <= 0 || height <= 0) return;
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_generateThumbnails) return;
    const size_t bytes = static_cast<size_t>(width) * static_cast<size_t>(height) * 3u;
    m_liveFbW = width;
    m_liveFbH = height;
    m_liveFbRgb.assign(rgb888, rgb888 + bytes);
}

bool SaveStateBrowser::ParseMetadataJson(const std::string& text, SaveSlotMetadata& ioMeta) {
    if (text.find("\"slot\"") == std::string::npos) return false;
    ioMeta.hasMetadata = true;
    ioMeta.timestampUtc = ExtractJsonString(text, "timestamp_utc");
    ioMeta.areaId = static_cast<uint8_t>(std::clamp<int64_t>(ExtractJsonInt(text, "area_id", 0), 0, 255));
    ioMeta.roomId = static_cast<uint8_t>(std::clamp<int64_t>(ExtractJsonInt(text, "room_id", 0), 0, 255));
    ioMeta.areaName = ExtractJsonString(text, "area_name");
    if (ioMeta.areaName.empty()) ioMeta.areaName = AreaName(ioMeta.areaId);
    ioMeta.character = ExtractJsonString(text, "character");
    if (ioMeta.character.empty()) ioMeta.character = "Soma";
    ioMeta.difficulty = ExtractJsonString(text, "difficulty");
    if (ioMeta.difficulty.empty()) ioMeta.difficulty = "Normal";
    ioMeta.level = static_cast<uint8_t>(std::clamp<int64_t>(ExtractJsonInt(text, "level", 1), 0, 99));
    ioMeta.hp = static_cast<int16_t>(ExtractJsonInt(text, "hp", 0));
    ioMeta.maxHp = static_cast<uint16_t>(ExtractJsonInt(text, "max_hp", 0));
    ioMeta.mp = static_cast<int16_t>(ExtractJsonInt(text, "mp", 0));
    ioMeta.maxMp = static_cast<uint16_t>(ExtractJsonInt(text, "max_mp", 0));
    ioMeta.gold = static_cast<uint32_t>(ExtractJsonInt(text, "gold", 0));
    ioMeta.soulTenths = static_cast<int>(ExtractJsonInt(text, "soul_tenths", 0));
    ioMeta.mapTenths = static_cast<int>(ExtractJsonInt(text, "map_tenths", 0));
    ioMeta.playtimeFrames = static_cast<uint32_t>(ExtractJsonInt(text, "playtime_frames", 0));
    ioMeta.inBossFight = ExtractJsonBool(text, "in_boss_fight", false);
    ioMeta.note = ExtractJsonString(text, "note");
    return true;
}

bool SaveStateBrowser::WriteMetadataJson(const std::filesystem::path& path, const SaveSlotMetadata& meta) {
    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    std::ofstream ofs(path);
    if (!ofs.is_open()) return false;
    ofs << "{\n"
        << "  \"version\": 1,\n"
        << "  \"slot\": " << meta.slot << ",\n"
        << "  \"timestamp_utc\": \"" << EscapeJson(meta.timestampUtc) << "\",\n"
        << "  \"area_id\": " << static_cast<int>(meta.areaId) << ",\n"
        << "  \"room_id\": " << static_cast<int>(meta.roomId) << ",\n"
        << "  \"area_name\": \"" << EscapeJson(meta.areaName) << "\",\n"
        << "  \"character\": \"" << EscapeJson(meta.character) << "\",\n"
        << "  \"difficulty\": \"" << EscapeJson(meta.difficulty) << "\",\n"
        << "  \"level\": " << static_cast<int>(meta.level) << ",\n"
        << "  \"hp\": " << meta.hp << ",\n"
        << "  \"max_hp\": " << meta.maxHp << ",\n"
        << "  \"mp\": " << meta.mp << ",\n"
        << "  \"max_mp\": " << meta.maxMp << ",\n"
        << "  \"gold\": " << meta.gold << ",\n"
        << "  \"soul_tenths\": " << meta.soulTenths << ",\n"
        << "  \"map_tenths\": " << meta.mapTenths << ",\n"
        << "  \"playtime_frames\": " << meta.playtimeFrames << ",\n"
        << "  \"in_boss_fight\": " << (meta.inBossFight ? "true" : "false") << ",\n"
        << "  \"note\": \"" << EscapeJson(meta.note) << "\"\n"
        << "}\n";
    return static_cast<bool>(ofs);
}

void SaveStateBrowser::LoadSlotLocked(int slot) {
    if (slot < 1 || slot > kSlotCount) return;
    const size_t idx = static_cast<size_t>(slot - 1);

    SaveSlotMetadata meta;
    meta.slot = slot;
    SaveSlotThumbnailRgba thumb;

    const auto sp = GetStatePath(slot);
    std::error_code ec;
    if (!sp.empty() && std::filesystem::exists(sp, ec) && std::filesystem::is_regular_file(sp, ec)) {
        meta.exists = true;
        meta.stateFileBytes = static_cast<uint64_t>(std::filesystem::file_size(sp, ec));
        const int64_t mt = FileMtimeTicks(sp);
        meta.modifiedEpochSec = mt;
        m_observedMtimes[idx] = mt;

        const auto mp = GetMetaPath(slot);
        if (std::filesystem::exists(mp, ec)) {
            std::ifstream ifs(mp);
            if (ifs.is_open()) {
                std::stringstream ss;
                ss << ifs.rdbuf();
                ParseMetadataJson(ss.str(), meta);
            }
        }

        const auto tp = GetThumbnailPath(slot);
        if (std::filesystem::exists(tp, ec)) {
            int w = 0, h = 0, ch = 0;
            unsigned char* pixels = stbi_load(tp.string().c_str(), &w, &h, &ch, 4);
            if (pixels && w > 0 && h > 0) {
                thumb.width = w;
                thumb.height = h;
                thumb.rgba.assign(pixels, pixels + static_cast<size_t>(w) * static_cast<size_t>(h) * 4u);
                meta.hasThumbnail = true;
            }
            if (pixels) stbi_image_free(pixels);
        }
    } else {
        m_observedMtimes[idx] = 0;
    }

    m_slots[idx] = std::move(meta);
    m_thumbs[idx] = std::move(thumb);
}

void SaveStateBrowser::RefreshSlots() {
    std::lock_guard<std::mutex> lock(m_mutex);
    for (int slot = 1; slot <= kSlotCount; ++slot) {
        LoadSlotLocked(slot);
    }
    ++m_thumbGeneration;
}

bool SaveStateBrowser::SaveSlotSidecar(int slot, const uint8_t* ewram, size_t ewramSize,
                                       const std::string& noteOverride) {
    if (slot < 1 || slot > kSlotCount) return false;
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_romPath.empty()) return false;

    const size_t idx = static_cast<size_t>(slot - 1);
    SaveSlotMetadata meta;
    meta.slot = slot;
    meta.hasMetadata = true;
    meta.timestampUtc = CurrentUtcTimestamp();
    meta.note = !noteOverride.empty() ? noteOverride : m_slots[idx].note;

    if (ewram && ewramSize >= Ewram::EWRAM_STRUCT_END) {
        meta.areaId = ewram[Ewram::CURRENT_AREA];
        meta.roomId = ewram[Ewram::CURRENT_ROOM];
        meta.areaName = AreaName(meta.areaId);
        meta.character = (ewram[Ewram::CURRENT_CHARACTER] == 0) ? "Soma" : "Julius";
        const uint8_t diff = (ewram[Ewram::DIFFICULTY_BYTE] >> 4) & 0x0Fu;
        meta.difficulty = (diff != 0) ? "Hard" : "Normal";
        meta.level = ewram[Ewram::CURRENT_LEVEL];
        meta.hp = ReadLe<int16_t>(ewram + Ewram::CURRENT_HP);
        meta.maxHp = ReadLe<uint16_t>(ewram + Ewram::MAX_HP);
        meta.mp = ReadLe<int16_t>(ewram + Ewram::CURRENT_MP);
        meta.maxMp = ReadLe<uint16_t>(ewram + Ewram::MAX_MP);
        meta.gold = ReadLe<uint32_t>(ewram + Ewram::CURRENT_GOLD);
        meta.soulTenths = aria::gameplay::AchievementSystem::ComputeSoulCompletionTenths(ewram, ewramSize);
        meta.mapTenths = aria::gameplay::AchievementSystem::ComputeMapCompletionTenths(ewram, ewramSize);
        meta.playtimeFrames = ReadLe<uint32_t>(ewram + Ewram::IN_GAME_TIMER);
        const uint32_t sf = ReadLe<uint32_t>(ewram + Ewram::STATE_FLAGS);
        meta.inBossFight = (sf & StateFlags::BOSS_FIGHT) != 0;
    } else {
        meta.areaName = "Title / Menu";
    }

    const auto sp = GetStatePath(slot);
    std::error_code ec;
    if (std::filesystem::exists(sp, ec)) {
        meta.exists = true;
        meta.stateFileBytes = static_cast<uint64_t>(std::filesystem::file_size(sp, ec));
        const int64_t mt = FileMtimeTicks(sp);
        meta.modifiedEpochSec = mt;
        m_observedMtimes[idx] = mt;
    }

    const bool metaOk = WriteMetadataJson(GetMetaPath(slot), meta);

    // Save live PNG thumbnail if enabled and framebuffer was captured
    SaveSlotThumbnailRgba thumb;
    if (m_generateThumbnails && m_liveFbW > 0 && m_liveFbH > 0 &&
        m_liveFbRgb.size() == static_cast<size_t>(m_liveFbW) * static_cast<size_t>(m_liveFbH) * 3u) {
        thumb.width = m_liveFbW;
        thumb.height = m_liveFbH;
        thumb.rgba.resize(static_cast<size_t>(m_liveFbW) * static_cast<size_t>(m_liveFbH) * 4u);
        for (size_t i = 0; i < static_cast<size_t>(m_liveFbW) * static_cast<size_t>(m_liveFbH); ++i) {
            thumb.rgba[i * 4 + 0] = m_liveFbRgb[i * 3 + 0];
            thumb.rgba[i * 4 + 1] = m_liveFbRgb[i * 3 + 1];
            thumb.rgba[i * 4 + 2] = m_liveFbRgb[i * 3 + 2];
            thumb.rgba[i * 4 + 3] = 255u;
        }
        const auto tp = GetThumbnailPath(slot);
        if (stbi_write_png(tp.string().c_str(), thumb.width, thumb.height, 4,
                           thumb.rgba.data(), thumb.width * 4) != 0) {
            meta.hasThumbnail = true;
        }
    }

    m_slots[idx] = std::move(meta);
    m_thumbs[idx] = std::move(thumb);
    ++m_thumbGeneration;
    return metaOk;
}

size_t SaveStateBrowser::PollForNewSaves(const uint8_t* ewram, size_t ewramSize) {
    // Poll filesystem every 15 guest frames (~4 times/sec) so overhead is negligible.
    std::vector<int> changedSlots;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_romPath.empty()) return 0;
        if ((m_pollCounter++ % 15u) != 0u) return 0;

        std::error_code ec;
        for (int slot = 1; slot <= kSlotCount; ++slot) {
            const auto sp = GetStatePath(slot);
            if (!std::filesystem::exists(sp, ec)) {
                if (m_observedMtimes[slot - 1] != 0) {
                    LoadSlotLocked(slot);
                    ++m_thumbGeneration;
                }
                continue;
            }
            const int64_t mt = FileMtimeTicks(sp);
            if (mt != 0 && mt != m_observedMtimes[slot - 1]) {
                changedSlots.push_back(slot);
            }
        }
    }

    for (int slot : changedSlots) {
        SaveSlotSidecar(slot, ewram, ewramSize);
    }
    return changedSlots.size();
}

bool SaveStateBrowser::SetSlotNote(int slot, const std::string& note) {
    if (slot < 1 || slot > kSlotCount) return false;
    std::lock_guard<std::mutex> lock(m_mutex);
    const size_t idx = static_cast<size_t>(slot - 1);
    m_slots[idx].note = note;
    if (m_romPath.empty()) return false;
    return WriteMetadataJson(GetMetaPath(slot), m_slots[idx]);
}

bool SaveStateBrowser::DeleteSlot(int slot) {
    if (slot < 1 || slot > kSlotCount) return false;
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_romPath.empty()) return false;

    std::error_code ec;
    std::filesystem::remove(GetStatePath(slot), ec);
    std::filesystem::remove(GetMetaPath(slot), ec);
    std::filesystem::remove(GetThumbnailPath(slot), ec);

    const size_t idx = static_cast<size_t>(slot - 1);
    m_slots[idx] = SaveSlotMetadata{};
    m_slots[idx].slot = slot;
    m_thumbs[idx] = SaveSlotThumbnailRgba{};
    m_observedMtimes[idx] = 0;
    ++m_thumbGeneration;
    return true;
}

std::vector<SaveSlotMetadata> SaveStateBrowser::GetAllSlots() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return std::vector<SaveSlotMetadata>(m_slots.begin(), m_slots.end());
}

SaveSlotMetadata SaveStateBrowser::GetSlot(int slot) const {
    if (slot < 1 || slot > kSlotCount) return {};
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_slots[static_cast<size_t>(slot - 1)];
}

bool SaveStateBrowser::GetSlotThumbnail(int slot, SaveSlotThumbnailRgba& outThumb) const {
    if (slot < 1 || slot > kSlotCount) return false;
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto& t = m_thumbs[static_cast<size_t>(slot - 1)];
    if (t.width <= 0 || t.height <= 0 || t.rgba.empty()) return false;
    outThumb = t;
    return true;
}

uint64_t SaveStateBrowser::GetThumbnailGeneration() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_thumbGeneration;
}

void SaveStateBrowser::Reset() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_romPath.clear();
    m_generateThumbnails = true;
    m_liveFbW = 0;
    m_liveFbH = 0;
    m_liveFbRgb.clear();
    for (int i = 0; i < kSlotCount; ++i) {
        m_slots[i] = SaveSlotMetadata{};
        m_slots[i].slot = i + 1;
        m_thumbs[i] = SaveSlotThumbnailRgba{};
        m_observedMtimes[i] = 0;
    }
    ++m_thumbGeneration;
    m_pollCounter = 0;
}

} // namespace aria::state
