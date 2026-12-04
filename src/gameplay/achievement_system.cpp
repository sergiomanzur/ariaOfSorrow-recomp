#include "gameplay/achievement_system.hpp"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <fstream>
#include <sstream>

#include "symbols/cvaos_symbols.hpp"

namespace aria::gameplay {
namespace {

using namespace aria::symbols::cvaos_us;

// Verified sSoulTypeBaseIndices (third_party/cvaos/src/player/soul_inventory.c:898):
// 0x37 (55 Red) + 0x18 (24 Blue) + 0x23 (35 Yellow) = 114 total collectible souls.
constexpr uint8_t kSoulTypeBaseCounts[3] = {0x37, 0x18, 0x23};
constexpr uint32_t kSoulInvBases[3] = {Ewram::RED_SOUL_INV, Ewram::BLUE_SOUL_INV, Ewram::YELLOW_SOUL_INV};
constexpr uint32_t kSoulInvGroupStrides[3] = {0x1Cu, 0x0Du, 0x12u};
constexpr int kTotalCollectibleSouls = 0x37 + 0x18 + 0x23; // 114

// Verified Map_GetCompletionTenths divisor (third_party/cvaos/src/engine/map_flags.c:67)
constexpr int kMapCompletionDivisor = 0x350; // 848 cells = 100.0%

constexpr AchievementDef kAchievementCatalog[] = {
    {"castle_corridor",    "Into the Eclipse",        "Enter the Castle Corridor and begin your ascent.",             "Story",      10},
    {"first_soul",         "Tactical Soul Awakens",   "Claim your first monster soul.",                               "Collection", 10},
    {"boss_creaking_skull","Bone Breaker",            "Defeat Creaking Skull in the Castle Corridor.",                "Boss",       15},
    {"boss_manticore",     "Beast Tamer",             "Defeat Manticore in the Chapel.",                              "Boss",       15},
    {"boss_big_golem",     "Colossus Crushed",        "Defeat Big Golem in the Dance Hall.",                          "Boss",       15},
    {"boss_headhunter",    "Three Faces of Terror",   "Defeat Headhunter in the Inner Quarters.",                     "Boss",       20},
    {"boss_death",         "Reaper's End",            "Defeat Death in the Clock Tower.",                             "Boss",       25},
    {"boss_legion",        "We Are Many",             "Defeat Legion in the Underground Cemetery.",                   "Boss",       25},
    {"boss_balore",        "Gaze of the Abyss",       "Defeat Balore in the Arena.",                                  "Boss",       25},
    {"boss_julius",        "Heir to the Whip",        "Defeat Julius Belmont in the Floating Garden.",                "Boss",       30},
    {"boss_graham",        "Throne of Darkness",      "Defeat Graham Jones atop the Demon Castle.",                   "Boss",       30},
    {"boss_chaos",         "Master of Chaos",         "Vanquish Chaos and break the cycle of the eclipse.",           "Story",      50},
    {"souls_50",           "Soul Seeker",             "Collect at least 50.0% of all enemy souls.",                   "Collection", 25},
    {"souls_100",          "Master of All Souls",     "Achieve 100.0% Soul Completion (all 114 monster souls).",      "Collection", 50},
    {"map_100",            "Castle Cartographer",     "Explore 100.0% of Dracula's Castle map.",                      "Collection", 50},
    {"level_50",           "Seasoned Hunter",         "Reach character Level 50.",                                    "Challenge",  20},
    {"wealth_100k",        "Hammer's Best Customer",  "Amass 100,000 Gold.",                                          "Challenge",  15},
    {"boss_rush_clear",    "Gauntlet Champion",       "Complete Boss Rush Mode.",                                     "Challenge",  30},
    {"hard_or_julius",     "Belmont Legacy",          "Clear Hard Mode or Julius Belmont Mode.",                      "Challenge",  40},
};
constexpr size_t kCatalogCount = sizeof(kAchievementCatalog) / sizeof(kAchievementCatalog[0]);

uint64_t CurrentEpochSec() {
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::seconds>(now).count());
}

uint16_t ReadU16(const uint8_t* p) {
    uint16_t v = 0;
    std::memcpy(&v, p, 2);
    return v;
}

uint32_t ReadU32(const uint8_t* p) {
    uint32_t v = 0;
    std::memcpy(&v, p, 4);
    return v;
}

int Popcount32(uint32_t v) {
    int c = 0;
    while (v) {
        v &= (v - 1u);
        ++c;
    }
    return c;
}

} // namespace

AchievementSystem::AchievementSystem() {
    m_entries.reserve(kCatalogCount);
    for (const auto& def : kAchievementCatalog) {
        AchievementEntry e;
        e.def = def;
        m_entries.push_back(e);
    }
}

AchievementSystem& AchievementSystem::Get() {
    static AchievementSystem instance;
    return instance;
}

void AchievementSystem::SetConfig(const config::AchievementsConfig& cfg) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_config = cfg;
    if (!m_config.showUnlockToasts) {
        m_toastQueue.clear();
    }
}

void AchievementSystem::SetSavePath(const std::filesystem::path& jsonPath) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_savePath = jsonPath;
}

bool AchievementSystem::LoadFromDisk() {
    std::lock_guard<std::mutex> lock(m_mutex);
    std::ifstream ifs(m_savePath);
    if (!ifs.is_open()) return false;

    std::ostringstream ss;
    ss << ifs.rdbuf();
    const std::string text = ss.str();

    // Parse simple JSON lines of the form: "id": <epoch>
    for (auto& entry : m_entries) {
        const std::string needle = std::string("\"") + entry.def.id + "\"";
        const auto pos = text.find(needle);
        if (pos == std::string::npos) continue;
        const auto colon = text.find(':', pos + needle.size());
        if (colon == std::string::npos) continue;
        try {
            const uint64_t ts = std::stoull(text.substr(colon + 1));
            entry.unlocked = true;
            entry.unlockedEpochSec = ts;
        } catch (...) {
        }
    }
    return true;
}

bool AchievementSystem::SaveToDisk() const {
    std::vector<std::pair<std::string, uint64_t>> unlocked;
    std::filesystem::path path;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        path = m_savePath;
        for (const auto& e : m_entries) {
            if (e.unlocked) {
                unlocked.emplace_back(e.def.id, e.unlockedEpochSec);
            }
        }
    }

    if (path.empty()) return false;
    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }

    std::ofstream ofs(path);
    if (!ofs.is_open()) return false;
    ofs << "{\n  \"version\": 1,\n  \"unlocked\": {\n";
    for (size_t i = 0; i < unlocked.size(); ++i) {
        ofs << "    \"" << unlocked[i].first << "\": " << unlocked[i].second;
        if (i + 1 < unlocked.size()) ofs << ",";
        ofs << "\n";
    }
    ofs << "  }\n}\n";
    return static_cast<bool>(ofs);
}

int AchievementSystem::CountUniqueSouls(const uint8_t* ewram, size_t ewramSize) {
    if (!ewram || ewramSize < Ewram::ABILITY_SOUL_INV) return 0;
    int uniqueOwned = 0;
    for (int t = 0; t < 3; ++t) {
        const uint32_t g0Base = kSoulInvBases[t];
        const uint32_t g1Base = g0Base + kSoulInvGroupStrides[t];
        for (int idx = 0; idx < kSoulTypeBaseCounts[t]; ++idx) {
            const uint32_t byteOff = static_cast<uint32_t>(idx >> 1);
            const int shift = (idx & 1) ? 4 : 0;
            const uint8_t c0 = (ewram[g0Base + byteOff] >> shift) & 0x0Fu;
            const uint8_t c1 = (ewram[g1Base + byteOff] >> shift) & 0x0Fu;
            if ((c0 + c1) > 0) {
                ++uniqueOwned;
            }
        }
    }
    return uniqueOwned;
}

int AchievementSystem::ComputeSoulCompletionTenths(const uint8_t* ewram, size_t ewramSize) {
    const int owned = CountUniqueSouls(ewram, ewramSize);
    return (owned * 1000) / kTotalCollectibleSouls;
}

int AchievementSystem::ComputeMapCompletionTenths(const uint8_t* ewram, size_t ewramSize) {
    if (!ewram || ewramSize < Ewram::MAP_CELLS + 2 * 40 * 8) return 0;
    int visited = 0;
    for (int half = 0; half < 2; ++half) {
        for (int row = 0; row < 40; ++row) {
            const uint32_t off = Ewram::MAP_CELLS + static_cast<uint32_t>((half * 40 + row) * 8);
            const uint32_t word = ReadU32(ewram + off);
            visited += Popcount32(word);
        }
    }
    return (visited * 1000) / kMapCompletionDivisor;
}

bool AchievementSystem::UnlockUnlockedLocked(size_t index) {
    if (index >= m_entries.size() || m_entries[index].unlocked) return false;
    m_entries[index].unlocked = true;
    m_entries[index].unlockedEpochSec = CurrentEpochSec();
    if (m_config.showUnlockToasts) {
        ActiveToast toast;
        toast.id = m_entries[index].def.id;
        toast.title = m_entries[index].def.title;
        toast.description = m_entries[index].def.description;
        toast.points = m_entries[index].def.points;
        toast.totalSec = 4.5f;
        toast.remainingSec = 4.5f;
        m_toastQueue.push_back(std::move(toast));
    }
    return true;
}

size_t AchievementSystem::UpdateFromGuest(const uint8_t* ewram, size_t ewramSize,
                                          bool cheatsActive, float dtSec) {
    size_t newlyUnlocked = 0;
    bool needSave = false;

    {
        std::lock_guard<std::mutex> lock(m_mutex);

        // Advance active toast timer even if achievements are paused/disabled
        if (!m_toastQueue.empty() && dtSec > 0.0f) {
            m_toastQueue.front().remainingSec -= dtSec;
            if (m_toastQueue.front().remainingSec <= 0.0f) {
                m_toastQueue.erase(m_toastQueue.begin());
            }
        }

        m_blockedByCheats = cheatsActive;
        if (!m_config.enableAchievements || cheatsActive) {
            return 0;
        }
        if (!ewram || ewramSize < Ewram::EWRAM_STRUCT_END) {
            return 0;
        }

        const uint8_t gameMode = ewram[Ewram::GAME_MODE];
        if (gameMode != static_cast<uint8_t>(TopGameMode::InGame) &&
            gameMode != static_cast<uint8_t>(TopGameMode::Credits)) {
            return 0;
        }

        // Evaluate cheap flags every frame; compute map/soul loops every 15 frames (or first tick)
        const uint8_t subMode = ewram[Ewram::SUB_MODE];
        const uint8_t area = ewram[Ewram::CURRENT_AREA];
        const uint8_t room = ewram[Ewram::CURRENT_ROOM];
        const uint8_t diffByte = ewram[Ewram::DIFFICULTY_BYTE];
        const uint8_t gameCleared = diffByte & 0x0Fu;
        const uint8_t difficultyMode = (diffByte >> 4) & 0x0Fu;
        const uint32_t bestBossRush = ReadU32(ewram + Ewram::BEST_BOSS_RUSH_TIME);
        const uint16_t bossFlags = ReadU16(ewram + Ewram::BOSS_EVENT_FLAGS);
        const uint32_t stateFlags = ReadU32(ewram + Ewram::STATE_FLAGS);
        const uint8_t level = ewram[Ewram::CURRENT_LEVEL];
        const uint32_t gold = ReadU32(ewram + Ewram::CURRENT_GOLD);

        if ((m_pollTick % 15u) == 0u) {
            m_lastSoulTenths = ComputeSoulCompletionTenths(ewram, ewramSize);
            m_lastMapTenths = ComputeMapCompletionTenths(ewram, ewramSize);
        }
        ++m_pollTick;

        const bool inCastle = (area == 0 && room >= 3) || (area >= 1 && area <= 12);
        const bool checks[kCatalogCount] = {
            /* 0  castle_corridor */    (gameMode == static_cast<uint8_t>(TopGameMode::InGame) &&
                                         subMode == static_cast<uint8_t>(InGameSubMode::Playing) &&
                                         inCastle && (stateFlags & StateFlags::ENDING_SEQUENCE) == 0),
            /* 1  first_soul */         (m_lastSoulTenths > 0),
            /* 2  creaking_skull */     (bossFlags & BossDefeatedFlags::CREAKING_SKULL) != 0,
            /* 3  manticore */          (bossFlags & BossDefeatedFlags::MANTICORE) != 0,
            /* 4  big_golem */          (bossFlags & BossDefeatedFlags::BIG_GOLEM) != 0,
            /* 5  headhunter */         (bossFlags & BossDefeatedFlags::HEADHUNTER) != 0,
            /* 6  death */              (bossFlags & BossDefeatedFlags::DEATH) != 0,
            /* 7  legion */             (bossFlags & BossDefeatedFlags::LEGION) != 0,
            /* 8  balore */             (bossFlags & BossDefeatedFlags::BALORE) != 0,
            /* 9  julius */             (bossFlags & BossDefeatedFlags::JULIUS) != 0,
            /* 10 graham */             (bossFlags & BossDefeatedFlags::GRAHAM) != 0,
            /* 11 chaos */              ((bossFlags & BossDefeatedFlags::CHAOS) != 0) || ((stateFlags & StateFlags::ENDING_CHAOS) != 0),
            /* 12 souls_50 */           (m_lastSoulTenths >= 500),
            /* 13 souls_100 */          (m_lastSoulTenths >= 1000),
            /* 14 map_100 */            (m_lastMapTenths >= 1000),
            /* 15 level_50 */           (level >= 50 && level <= 99),
            /* 16 wealth_100k */        (gold >= 100000u && gold <= 999999u),
            /* 17 boss_rush_clear */    ((stateFlags & StateFlags::BOSS_RUSH_CLEARED) != 0) || (bestBossRush > 0),
            /* 18 hard_or_julius */     ((gameCleared != 0 && difficultyMode != 0) || ((stateFlags & StateFlags::ENDING_JULIUS) != 0)),
        };

        for (size_t i = 0; i < kCatalogCount; ++i) {
            if (checks[i] && UnlockUnlockedLocked(i)) {
                ++newlyUnlocked;
                needSave = true;
            }
        }
    }

    if (needSave) {
        SaveToDisk();
    }
    return newlyUnlocked;
}

std::vector<AchievementEntry> AchievementSystem::GetAllAchievements() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_entries;
}

AchievementSummary AchievementSystem::GetSummary() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    AchievementSummary s;
    s.enabled = m_config.enableAchievements;
    s.blockedByCheats = m_blockedByCheats;
    s.totalCount = m_entries.size();
    s.lastSoulCompletionTenths = m_lastSoulTenths;
    s.lastMapCompletionTenths = m_lastMapTenths;
    for (const auto& e : m_entries) {
        s.totalPoints += e.def.points;
        if (e.unlocked) {
            ++s.unlockedCount;
            s.unlockedPoints += e.def.points;
        }
    }
    return s;
}

bool AchievementSystem::GetActiveToast(ActiveToast& outToast) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_toastQueue.empty()) return false;
    outToast = m_toastQueue.front();
    return true;
}

void AchievementSystem::ResetProgress(bool deleteFile) {
    std::filesystem::path path;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        for (auto& e : m_entries) {
            e.unlocked = false;
            e.unlockedEpochSec = 0;
        }
        m_toastQueue.clear();
        path = m_savePath;
    }
    if (deleteFile && !path.empty()) {
        std::error_code ec;
        std::filesystem::remove(path, ec);
    } else if (!path.empty()) {
        SaveToDisk();
    }
}

void AchievementSystem::Reset() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_config = config::AchievementsConfig{};
    for (auto& e : m_entries) {
        e.unlocked = false;
        e.unlockedEpochSec = 0;
    }
    m_toastQueue.clear();
    m_blockedByCheats = false;
    m_lastSoulTenths = 0;
    m_lastMapTenths = 0;
    m_pollTick = 0;
}

} // namespace aria::gameplay
