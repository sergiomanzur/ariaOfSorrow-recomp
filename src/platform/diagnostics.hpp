#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>

namespace aria::platform {

struct PerfSnapshot {
    static constexpr size_t kHistorySize = 240;

    float lastFrameMs = 0.0f;
    float avgFrameMs = 0.0f;
    float minFrameMs = 0.0f;
    float maxFrameMs = 0.0f;
    float p99FrameMs = 0.0f;
    float avgFps = 0.0f;
    float onePercentLowFps = 0.0f;
    size_t sampleCount = 0;
    uint64_t totalFrames = 0;
    uint64_t jankFrames = 0; // Frames exceeding 22.0 ms
    std::array<float, kHistorySize> orderedHistoryMs{};
};

struct GuestBreadcrumb {
    uint64_t frameCount = 0;
    uint8_t gameMode = 0;
    uint8_t subMode = 0;
    uint8_t areaId = 0;
    uint8_t roomId = 0;
    uint32_t guestPc = 0;
};

class Diagnostics {
public:
    static Diagnostics& Get();

    // Performance profiler (call RecordHostPresent() from render loop or
    // RecordFrameDeltaMs() directly in deterministic unit tests).
    void RecordHostPresent();
    void RecordFrameDeltaMs(float deltaMs);
    PerfSnapshot GetPerfSnapshot() const;

    // Lock-free breadcrumbs updated on every guest frame for crash reports.
    void UpdateBreadcrumb(const GuestBreadcrumb& crumb);
    GuestBreadcrumb GetBreadcrumb() const;

    void SetBuildAndRomInfo(std::string romSha1, std::string exeDir);

    // Fatal signal / unhandled exception handler writing aria_crash.log.
    void InstallCrashHandlers(const std::filesystem::path& crashLogPath);
    void UninstallCrashHandlers();
    bool AreCrashHandlersInstalled() const { return m_handlersInstalled.load(std::memory_order_acquire); }

    // Write a full structured diagnostic report on demand (or from crash path).
    bool WriteDiagnosticReport(const std::filesystem::path& outputPath,
                               const std::string& reason = "Manual Export") const;

    void Reset();

private:
    Diagnostics() = default;

    mutable std::mutex m_perfMutex;
    std::array<float, PerfSnapshot::kHistorySize> m_ring{};
    size_t m_ringWriteIdx = 0;
    size_t m_ringCount = 0;
    uint64_t m_totalFrames = 0;
    uint64_t m_jankFrames = 0;
    uint64_t m_lastPresentNs = 0;

    std::atomic<uint64_t> m_crumbFrame{0};
    std::atomic<uint32_t> m_crumbPackedState{0}; // mode | subMode<<8 | area<<16 | room<<24
    std::atomic<uint32_t> m_crumbPc{0};

    std::atomic<bool> m_handlersInstalled{false};
    std::string m_romSha1;
    std::string m_exeDir;
    std::filesystem::path m_crashLogPath;
};

} // namespace aria::platform
