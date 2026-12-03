#undef NDEBUG
#include <cassert>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "mods/mod_manager.hpp"
#include "symbols/cvaos_symbols.hpp"

namespace fs = std::filesystem;

static void WriteText(const fs::path& p, const std::string& content) {
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary);
    f.write(content.data(), static_cast<std::streamsize>(content.size()));
}

int main() {
    std::cout << "Running ModManagerTest (P6 Modding Engine)...\n";
    using namespace aria::mods;

    // 1. SemVer parsing & comparison
    SemVer v1, v2;
    assert(SemVer::Parse("1.2.3", v1));
    assert(SemVer::Parse("1.2.0", v2));
    assert(v1 >= v2);
    assert(!(v2 >= v1));
    assert(!SemVer::Parse("bad_ver", v1));

    // 2. Manifest JSON parsing & security rejection (path traversal)
    ModManifest manifest;
    std::string err;
    const bool badPath = ModManager::ParseManifestJson(
        R"({"id":"evil","assets_dir":"../../etc"})", manifest, &err);
    assert(!badPath);
    assert(!err.empty());

    // 3. Multi-mod discovery, dependency ordering, priority VFS, cycle detection
    const fs::path tmpRoot = fs::temp_directory_path() / "aria_test_mods_p6";
    std::error_code ec;
    fs::remove_all(tmpRoot, ec);

    WriteText(tmpRoot / "base_lib" / "mod.json", R"({
        "id": "base_lib",
        "name": "Base Library",
        "version": "1.2.0",
        "priority": 10,
        "assets_dir": "assets",
        "audio_pack": "music"
    })");
    WriteText(tmpRoot / "base_lib" / "assets" / "ui" / "theme.txt", "from_base");
    WriteText(tmpRoot / "base_lib" / "music" / "02.wav", "base_wav");

    WriteText(tmpRoot / "hd_pack" / "mod.json", R"({
        "id": "hd_pack",
        "name": "HD Overhaul",
        "version": "2.0.0",
        "priority": 50,
        "dependencies": ["base_lib>=1.0.0"],
        "assets_dir": "assets",
        "ewram_patches": [
            {"offset": "0x1327E", "size": 2, "value": 777, "once": true}
        ]
    })");
    WriteText(tmpRoot / "hd_pack" / "assets" / "ui" / "theme.txt", "from_hd_pack");

    // Missing dependency mod
    WriteText(tmpRoot / "broken_dep" / "mod.json", R"({
        "id": "broken_dep",
        "version": "1.0.0",
        "dependencies": ["nonexistent_mod"]
    })");

    // Cyclic dependency mods
    WriteText(tmpRoot / "cycle_a" / "mod.json", R"({
        "id": "cycle_a",
        "version": "1.0.0",
        "dependencies": ["cycle_b"]
    })");
    WriteText(tmpRoot / "cycle_b" / "mod.json", R"({
        "id": "cycle_b",
        "version": "1.0.0",
        "dependencies": ["cycle_a"]
    })");

    auto& mgr = ModManager::Get();
    mgr.Reset();
    aria::config::ModsConfig mcfg;
    mcfg.enableMods = false; // Faithful core default: completely inert when off
    mgr.SetConfig(mcfg);

    const size_t found = mgr.ScanAndLoad(tmpRoot);
    assert(found == 5);
    assert(!mgr.IsModActive("hd_pack")); // master switch OFF
    assert(!mgr.ResolveAssetPath("ui/theme.txt").has_value());

    // Enable modding engine
    mgr.SetEnabled(true);
    assert(mgr.IsModActive("base_lib"));
    assert(mgr.IsModActive("hd_pack"));
    assert(!mgr.IsModActive("broken_dep"));
    assert(!mgr.IsModActive("cycle_a"));
    assert(!mgr.IsModActive("cycle_b"));

    // Verify load order: base_lib must load before hd_pack; VFS returns highest priority (hd_pack)
    auto activeHighFirst = mgr.GetActiveModsInPriorityOrder();
    assert(activeHighFirst.size() == 2);
    assert(activeHighFirst[0]->manifest.id == "hd_pack");
    assert(activeHighFirst[1]->manifest.id == "base_lib");

    auto resolved = mgr.ResolveAssetPath("ui/theme.txt");
    assert(resolved.has_value());
    assert(resolved->string().find("hd_pack") != std::string::npos);

    // Path traversal must be rejected
    assert(!mgr.ResolveAssetPath("../base_lib/mod.json").has_value());

    // Audio overlay dirs should include base_lib/music
    auto audioDirs = mgr.GetAudioOverlayDirectories();
    assert(!audioDirs.empty());

    // Disabling base_lib cascades DependencyError to hd_pack
    assert(mgr.SetModEnabled("base_lib", false));
    assert(!mgr.IsModActive("base_lib"));
    assert(!mgr.IsModActive("hd_pack"));
    assert(mgr.SetModEnabled("base_lib", true));
    assert(mgr.IsModActive("hd_pack"));

    // 4. Declarative EWRAM patch + function/frame hooks
    std::vector<uint8_t> ewram(aria::symbols::EWRAM_SIZE, 0);
    int fnCalls = 0;
    int frameCalls = 0;
    mgr.RegisterFunctionHook("hd_pack", aria::symbols::cvaos_us::Functions::PLAY_SONG,
                             [&](ModHookContext& ctx) {
                                 assert(ctx.entryPc == aria::symbols::cvaos_us::Functions::PLAY_SONG);
                                 ++fnCalls;
                             });
    mgr.RegisterFrameHook("hd_pack", [&](uint8_t*, size_t, uint64_t) { ++frameCalls; });

    uint32_t regs[16]{};
    mgr.DispatchFunctionEntry(aria::symbols::cvaos_us::Functions::PLAY_SONG, regs, ewram.data(), ewram.size());
    mgr.DispatchFrame(ewram.data(), ewram.size(), 1);
    assert(fnCalls == 1);
    assert(frameCalls == 1);

    uint16_t patchedHp = 0;
    std::memcpy(&patchedHp, ewram.data() + 0x1327E, 2);
    assert(patchedHp == 777);

    // Turning master switch off makes dispatch strictly inert
    mgr.SetEnabled(false);
    mgr.DispatchFunctionEntry(aria::symbols::cvaos_us::Functions::PLAY_SONG, regs, ewram.data(), ewram.size());
    mgr.DispatchFrame(ewram.data(), ewram.size(), 2);
    assert(fnCalls == 1);
    assert(frameCalls == 1);

    // 5. Atomic mod state serialization & rollback on corruption/rejection
    uint32_t modAVal = 111;
    uint32_t modBVal = 222;
    bool rejectModB = false;

    mgr.RegisterStateSerializer(
        "mod_a",
        [&](std::vector<uint8_t>& out) {
            out.resize(4);
            std::memcpy(out.data(), &modAVal, 4);
            return true;
        },
        [&](const uint8_t* data, size_t len) {
            if (len != 4) return false;
            std::memcpy(&modAVal, data, 4);
            return true;
        });
    mgr.RegisterStateSerializer(
        "mod_b",
        [&](std::vector<uint8_t>& out) {
            out.resize(4);
            std::memcpy(out.data(), &modBVal, 4);
            return true;
        },
        [&](const uint8_t* data, size_t len) {
            if (rejectModB || len != 4) return false;
            std::memcpy(&modBVal, data, 4);
            return true;
        });

    std::vector<uint8_t> savedBlob;
    assert(mgr.SerializeAllModStates(savedBlob));

    // Mutate live states, then restore cleanly
    modAVal = 999;
    modBVal = 888;
    assert(mgr.DeserializeAllModStates(savedBlob.data(), savedBlob.size(), &err));
    assert(modAVal == 111 && modBVal == 222);

    // Corrupt CRC byte: must fail AND leave current state completely intact!
    modAVal = 555;
    modBVal = 666;
    std::vector<uint8_t> corruptBlob = savedBlob;
    corruptBlob.back() ^= 0x55;
    assert(!mgr.DeserializeAllModStates(corruptBlob.data(), corruptBlob.size(), &err));
    assert(modAVal == 555 && modBVal == 666);

    // Second mod rejects state mid-load: mod_a MUST roll back atomically to 555!
    rejectModB = true;
    assert(!mgr.DeserializeAllModStates(savedBlob.data(), savedBlob.size(), &err));
    assert(modAVal == 555 && modBVal == 666);

    mgr.Reset();
    fs::remove_all(tmpRoot, ec);
    std::cout << "All ModManagerTest assertions passed!\n";
    return 0;
}
