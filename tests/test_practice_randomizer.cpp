#undef NDEBUG
#include <cassert>
#include <cstring>
#include <iostream>
#include <unordered_set>
#include <vector>

#include "gameplay/practice_randomizer.hpp"
#include "symbols/cvaos_symbols.hpp"

int main() {
    std::cout << "Running PracticeRandomizerTest (Warper, Debug Menus, Randomizer)...\n";
    using namespace aria::gameplay;
    using namespace aria::symbols::cvaos_us;

    auto& pr = PracticeRandomizer::Get();
    pr.Reset();

    // Build synthetic ROM with valid sAreaRoomTables (area 0 room 10 = Creaking Skull @ 0x0850F58C)
    std::vector<uint8_t> rom(0x520000, 0);
    auto writeRom32 = [&](uint32_t off, uint32_t val) {
        std::memcpy(rom.data() + off, &val, 4);
    };
    // Area 0 table at ROM offset 0x50E9AC (0x0850E9AC), Area 1 table at 0x50EA60
    writeRom32(RomTables::AREA_ROOM_TABLES + 0 * 4, 0x0850E9ACu);
    writeRom32(RomTables::AREA_ROOM_TABLES + 1 * 4, 0x0850EA60u);
    writeRom32(0x50E9ACu + 10 * 4, 0x0850F58Cu); // Area 0 Room 10 (Creaking Skull)
    writeRom32(0x50E9ACu + 3 * 4,  0x0850F15Cu); // Area 0 Room 3 (Entrance)

    assert(PracticeRandomizer::ResolveRoomDefPointer(rom.data(), rom.size(), 0, 10) == 0x0850F58Cu);
    assert(PracticeRandomizer::ResolveRoomDefPointer(rom.data(), rom.size(), 0, 3) == 0x0850F15Cu);
    assert(PracticeRandomizer::ResolveRoomDefPointer(rom.data(), rom.size(), 99, 0) == 0);

    std::vector<uint8_t> ewram(aria::symbols::EWRAM_SIZE, 0);
    ewram[Ewram::GAME_MODE] = static_cast<uint8_t>(TopGameMode::InGame);
    uint16_t bossFlags = 0x0800u; // Creaking Skull defeated
    std::memcpy(ewram.data() + Ewram::BOSS_EVENT_FLAGS, &bossFlags, 2);

    // 1. Warper strictly gated when disabled
    assert(!pr.RequestPresetWarp(11, true));

    aria::config::PracticeConfig pCfg;
    pCfg.enablePracticeTools = true;
    pCfg.enableDebugMenus = false;
    pr.SetPracticeConfig(pCfg);

    // Preset 11 = Boss: Creaking Skull (Area 0, Room 10)
    const WarpPreset* cs = PracticeRandomizer::GetWarpPreset(11);
    assert(cs != nullptr && cs->areaId == 0 && cs->roomId == 10 && cs->resetBossFlagBit == 0x0800u);
    assert(pr.RequestPresetWarp(11, true));
    assert(pr.ApplyPending(ewram.data(), ewram.size(), rom.data(), rom.size()));

    uint32_t destPtr = 0;
    std::memcpy(&destPtr, ewram.data() + Ewram::ROOM_JUMP_DEST, 4);
    assert(destPtr == 0x0850F58Cu);
    assert(ewram[Ewram::SUB_MODE] == static_cast<uint8_t>(InGameSubMode::RoomJump));
    assert(ewram[Ewram::SUB_MODE_STEP] == 0);
    std::memcpy(&bossFlags, ewram.data() + Ewram::BOSS_EVENT_FLAGS, 2);
    assert((bossFlags & 0x0800u) == 0); // Reset for practice!

    // 2. Konami Developer Debug Menus (gated by enableDebugMenus)
    assert(!pr.RequestDebugMenu(DebugMenuKind::TestMenu1967));
    pCfg.enableDebugMenus = true;
    pr.SetPracticeConfig(pCfg);

    bool gfxInitCalled = false;
    assert(pr.RequestDebugMenu(DebugMenuKind::TestMenu1967));
    assert(pr.ApplyPending(ewram.data(), ewram.size(), rom.data(), rom.size(),
                           [&](DebugMenuKind k) {
                               assert(k == DebugMenuKind::TestMenu1967);
                               gfxInitCalled = true;
                           }));
    assert(gfxInitCalled);
    assert(ewram[Ewram::GAME_MODE] == static_cast<uint8_t>(TopGameMode::DebugTestMenu));
    assert(ewram[Ewram::GAME_MODE_STAGE] == 0);
    assert(ewram[Ewram::GAME_MODE_SUBSTAGE] == 0);

    assert(pr.RequestDebugMenu(DebugMenuKind::EventMenu4531));
    assert(pr.ApplyPending(ewram.data(), ewram.size(), rom.data(), rom.size()));
    assert(ewram[Ewram::GAME_MODE] == static_cast<uint8_t>(TopGameMode::DebugEventMenu));

    // 3. Seeded In-Process Randomizer (deterministic, safe logic, zero ROM patching)
    aria::config::RandomizerConfig rCfg;
    rCfg.enableRandomizer = true;
    rCfg.seed = 424242u;
    rCfg.randomizeEnemies = true;
    rCfg.randomizeSoulDrops = true;
    rCfg.randomizeItemPickups = true;
    rCfg.safeLogic = true;
    pr.SetRandomizerConfig(rCfg);

    // Bosses must NEVER be randomized when safeLogic is on
    assert(pr.PickRandomizedEnemy(0, 10, 4, 33) == 33);   // Creaking Skull
    assert(pr.PickRandomizedEnemy(9, 4, 1, 111) == 111);  // Graham
    assert(pr.PickRandomizedEnemy(11, 20, 1, 112) == 112);// Chaos

    // Regular enemies deterministically map to a valid safe enemy (and match across repeated calls!)
    const uint8_t e1 = pr.PickRandomizedEnemy(0, 3, 2, 1); // Zombie
    const uint8_t e2 = pr.PickRandomizedEnemy(0, 3, 2, 1);
    assert(e1 == e2);
    assert(PracticeRandomizer::IsSafeRegularEnemy(e1));

    // RoomEntity_Spawn hook redirects R0 into unused EWRAM scratch without modifying ROM!
    const uint32_t recRomOff = 0x10000;
    uint8_t origRec[12] = {0x40, 0x00, 0x80, 0x00, 2, 1, 1, 0, 0, 0, 0, 0}; // kind=1 (Enemy), id=1 (Zombie)
    std::memcpy(rom.data() + recRomOff, origRec, 12);
    ewram[Ewram::CURRENT_AREA] = 0;
    ewram[Ewram::CURRENT_ROOM] = 3;

    uint32_t regs[16]{};
    regs[0] = aria::symbols::ROM_BASE + recRomOff;
    pr.OnRoomEntitySpawn(regs, ewram.data(), ewram.size(), rom.data(), rom.size());
    assert(rom[recRomOff + 6] == 1); // ROM untouched!
    if (e1 != 1) {
        assert(regs[0] == aria::symbols::EWRAM_BASE + Ewram::RANDOMIZER_RECORD_SCRATCH);
        assert(ewram[Ewram::RANDOMIZER_RECORD_SCRATCH + 6] == e1);
    }

    // Soul drop permutation: key progression souls stay fixed, non-key souls form a bijection
    const auto p0 = pr.PermuteSoulDrop(1, 0);
    const auto p1 = pr.PermuteSoulDrop(1, 1);
    const auto p2 = pr.PermuteSoulDrop(1, 2);
    assert(p0.first == 1 && p0.second == 0); // Flying Armor
    assert(p1.first == 1 && p1.second == 1); // Black Panther
    assert(p2.first == 1 && p2.second == 2); // Giant Bat

    std::unordered_set<uint16_t> seenSouls;
    constexpr uint8_t kCounts[3] = {56, 24, 36};
    for (uint8_t t = 0; t < 3; ++t) {
        for (uint8_t s = 0; s < kCounts[t]; ++s) {
            auto [mt, ms] = pr.PermuteSoulDrop(t, s);
            assert(mt < 3 && ms < kCounts[mt]);
            const uint16_t key = static_cast<uint16_t>((mt << 8) | ms);
            assert(seenSouls.insert(key).second); // Strict 1-to-1 bijection!
        }
    }

    // Item drop permutation: strict 1-to-1 bijection on global IDs 1..136
    std::unordered_set<uint16_t> seenItems;
    for (uint16_t id = 1; id <= 136; ++id) {
        const uint16_t mapped = pr.PermuteGlobalItemDrop(id);
        assert(mapped >= 1 && mapped <= 136);
        assert(seenItems.insert(mapped).second);
    }

    pr.Reset();
    std::cout << "All PracticeRandomizerTest assertions passed!\n";
    return 0;
}
