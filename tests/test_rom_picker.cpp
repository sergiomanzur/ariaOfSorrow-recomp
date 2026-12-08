#undef NDEBUG
#include <algorithm>
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "../src/core/rom_validator.hpp"
#include "../src/platform/rom_picker.hpp"

namespace fs = std::filesystem;
using aria::platform::RomPicker;

namespace {

struct ScopedTempDir {
    fs::path dir;
    explicit ScopedTempDir(const std::string& name) {
        dir = fs::temp_directory_path() / ("aria_rom_picker_test_" + name);
        std::error_code ec;
        fs::remove_all(dir, ec);
        fs::create_directories(dir);
    }
    ~ScopedTempDir() {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
};

void WriteDummyFile(const fs::path& p, size_t sizeBytes, char fill = 'A') {
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary);
    assert(out.is_open());
    if (sizeBytes > 0) {
        std::string chunk(std::min<size_t>(sizeBytes, 65536), fill);
        size_t remaining = sizeBytes;
        while (remaining > 0) {
            const size_t n = std::min(remaining, chunk.size());
            out.write(chunk.data(), static_cast<std::streamsize>(n));
            remaining -= n;
        }
    }
    out.close();
}

void TestExtensionAndSizeHelpers() {
    assert(RomPicker::IsRomFileName("Castlevania - Aria of Sorrow (USA).gba"));
    assert(RomPicker::IsRomFileName("C:/ROMs/ARIA.GBA"));
    assert(RomPicker::IsRomFileName("/storage/emulated/0/Download/cvaos.Gba"));
    assert(!RomPicker::IsRomFileName("Castlevania.zip"));
    assert(!RomPicker::IsRomFileName("Castlevania.gba.zip"));
    assert(!RomPicker::IsRomFileName("bios.bin"));
    assert(!RomPicker::IsRomFileName("save.sav"));
    assert(!RomPicker::IsRomFileName("no_extension"));
    assert(!RomPicker::IsRomFileName(""));

    assert(RomPicker::FormatByteSize(512) == "512 B");
    assert(RomPicker::FormatByteSize(16 * 1024) == "16.0 KB");
    assert(RomPicker::FormatByteSize(8 * 1024 * 1024) == "8.00 MB");

    std::cout << "[PASS] TestExtensionAndSizeHelpers\n";
}

void TestDirectoryListingAndSorting() {
    ScopedTempDir tmp("listing");
    fs::create_directories(tmp.dir / "zeta_dir");
    fs::create_directories(tmp.dir / "Alpha_dir");
    WriteDummyFile(tmp.dir / "readme.txt", 128);
    WriteDummyFile(tmp.dir / "archive.zip", 2048);
    WriteDummyFile(tmp.dir / "b_game.GBA", 4096);
    WriteDummyFile(tmp.dir / "a_game.gba", 1024);

    std::string err;
    const auto filtered = RomPicker::ListDirectoryEntries(tmp.dir, false, &err);
    assert(err.empty());
    // Expect 2 directories first (Alpha_dir, zeta_dir), then 2 .gba files (a_game.gba, b_game.GBA)
    assert(filtered.size() == 4);
    assert(filtered[0].isDirectory && filtered[0].name == "Alpha_dir");
    assert(filtered[1].isDirectory && filtered[1].name == "zeta_dir");
    assert(!filtered[2].isDirectory && filtered[2].name == "a_game.gba" && filtered[2].sizeBytes == 1024);
    assert(!filtered[3].isDirectory && filtered[3].name == "b_game.GBA" && filtered[3].sizeBytes == 4096);

    const auto allFiles = RomPicker::ListDirectoryEntries(tmp.dir, true, &err);
    assert(err.empty());
    assert(allFiles.size() == 6);

    const auto missing = RomPicker::ListDirectoryEntries(tmp.dir / "does_not_exist", false, &err);
    assert(missing.empty());
    assert(!err.empty());

    std::cout << "[PASS] TestDirectoryListingAndSorting\n";
}

void TestAutoDiscovery() {
    ScopedTempDir tmp("autodiscover");
    const fs::path canonical = tmp.dir / RomPicker::kDefaultRomFileName;
    const fs::path shortRom = tmp.dir / RomPicker::kShortRomFileName;
    const fs::path renamedRom = tmp.dir / "my_backup_aos.gba";
    const fs::path tinyGba = tmp.dir / "homebrew.gba";

    WriteDummyFile(canonical, 1024);
    WriteDummyFile(shortRom, 1024);
    WriteDummyFile(renamedRom, aria::core::RomValidator::EXPECTED_ROM_SIZE, 0);
    WriteDummyFile(tinyGba, 512); // Wrong size: should NOT be returned by 8 MiB scan

    const auto candidates = RomPicker::AutoDiscoverRomCandidates(tmp.dir);
    auto hasName = [&](const std::string& filename) {
        return std::any_of(candidates.begin(), candidates.end(),
                           [&](const fs::path& p) { return p.filename().string() == filename; });
    };

    assert(hasName(RomPicker::kDefaultRomFileName));
    assert(hasName(RomPicker::kShortRomFileName));
    assert(hasName("my_backup_aos.gba"));
    assert(!hasName("homebrew.gba"));

    std::cout << "[PASS] TestAutoDiscovery\n";
}

void TestFinalizeAndCleanupTemporaryImport() {
    ScopedTempDir tmp("finalize");
    const fs::path desktopRom = tmp.dir / "desktop_rom.gba";
    WriteDummyFile(desktopRom, 256, 'D');

    // Non-temporary pick (desktop): returns absolute path and does NOT copy or delete.
    std::string finalPath;
    std::string err;
    assert(RomPicker::FinalizePickedRom(desktopRom, false, tmp.dir / "storage", finalPath, err));
    assert(err.empty());
    assert(fs::path(finalPath).is_absolute());
    assert(fs::exists(desktopRom));
    RomPicker::CleanupTemporaryImport(desktopRom, false);
    assert(fs::exists(desktopRom)); // Must NEVER delete a non-temporary user file!

    // Temporary pick (Android SAF staging): atomically moves into storageDir / kDefaultRomFileName.
    const fs::path storageDir = tmp.dir / "android_internal";
    const fs::path staging1 = storageDir / RomPicker::kAndroidStagingName;
    WriteDummyFile(staging1, 512, '1');
    assert(RomPicker::FinalizePickedRom(staging1, true, storageDir, finalPath, err));
    assert(err.empty());
    assert(fs::path(finalPath).filename().string() == RomPicker::kDefaultRomFileName);
    assert(fs::exists(finalPath));
    assert(!fs::exists(staging1));

    // Replacing an existing imported ROM succeeds cleanly.
    const fs::path staging2 = storageDir / RomPicker::kAndroidStagingName;
    WriteDummyFile(staging2, 1024, '2');
    assert(RomPicker::FinalizePickedRom(staging2, true, storageDir, finalPath, err));
    assert(err.empty());
    assert(fs::file_size(finalPath) == 1024);
    assert(!fs::exists(staging2));

    // Cleanup of a failed temporary import removes staging file cleanly.
    const fs::path failedStaging = storageDir / RomPicker::kAndroidStagingName;
    WriteDummyFile(failedStaging, 128, 'X');
    assert(fs::exists(failedStaging));
    RomPicker::CleanupTemporaryImport(failedStaging, true);
    assert(!fs::exists(failedStaging));

    std::cout << "[PASS] TestFinalizeAndCleanupTemporaryImport\n";
}

void TestPlatformRootsAndExeDir() {
    const fs::path exeDir = RomPicker::GetExecutableDir(nullptr);
    assert(!exeDir.empty());
    assert(fs::exists(exeDir));

    const auto roots = RomPicker::GetQuickAccessRoots(exeDir);
    assert(!roots.empty());
    for (const auto& r : roots) {
        assert(!r.label.empty());
        assert(fs::exists(r.path));
    }

    const auto fsRoots = RomPicker::GetFilesystemRoots();
    assert(!fsRoots.empty());

    std::cout << "[PASS] TestPlatformRootsAndExeDir (" << roots.size()
              << " quick roots, " << fsRoots.size() << " fs roots)\n";
}

} // namespace

int main() {
    std::cout << "--- Running RomPicker Unit Tests ---\n";
    TestExtensionAndSizeHelpers();
    TestDirectoryListingAndSorting();
    TestAutoDiscovery();
    TestFinalizeAndCleanupTemporaryImport();
    TestPlatformRootsAndExeDir();
    std::cout << "--- All RomPicker Tests Passed! ---\n";
    return 0;
}
