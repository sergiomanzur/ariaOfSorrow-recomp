#include "platform/diagnostics.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>
#include <vector>

#include "audio/audio_system.hpp"
#include "config/config_system.hpp"
#include "gameplay/achievement_system.hpp"
#include "gameplay/practice_randomizer.hpp"
#include "graphics/frame_interpolation.hpp"
#include "graphics/hd_asset_pack.hpp"
#include "mods/mod_manager.hpp"
#include "platform/accessibility_deck.hpp"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace aria::platform {
namespace {

constexpr size_t kMaxCrashPath = 512;
char g_crashLogPathBuf[kMaxCrashPath] = "aria_crash.log";

uint64_t SteadyNowNs() {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(now).count());
}

std::string CurrentIsoUtcTime() {
    const std::time_t now = std::time(nullptr);
    std::tm tmBuf{};
#if defined(_WIN32)
    gmtime_s(&tmBuf, &now);
#else
    gmtime_r(&now, &tmBuf);
#endif
    char buf[32]{};
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tmBuf);
    return buf;
}

void WriteMinimalCrashFile(const char* faultLabel, uint64_t faultCode) {
    FILE* f = std::fopen(g_crashLogPathBuf, "w");
    if (!f) return;
    const GuestBreadcrumb c = Diagnostics::Get().GetBreadcrumb();
    std::fprintf(f,
                 "=== AriaRecomp Fatal Crash Diagnostic ===\n"
                 "Fault:      %s (code=0x%llX)\n"
                 "GuestFrame: %llu\n"
                 "GameMode:   %u  SubMode: %u\n"
                 "Area/Room:  Area %u, Room %u\n"
                 "GuestPC:    0x%08X\n",
                 faultLabel ? faultLabel : "Unknown",
                 static_cast<unsigned long long>(faultCode),
                 static_cast<unsigned long long>(c.frameCount),
                 static_cast<unsigned>(c.gameMode),
                 static_cast<unsigned>(c.subMode),
                 static_cast<unsigned>(c.areaId),
                 static_cast<unsigned>(c.roomId),
                 c.guestPc);
    std::fflush(f);
    std::fclose(f);
}

void SignalCrashHandler(int sig) {
    const char* name = "SIGNAL";
    switch (sig) {
        case SIGSEGV: name = "SIGSEGV (Segmentation Fault)"; break;
        case SIGABRT: name = "SIGABRT (Abort)"; break;
        case SIGFPE:  name = "SIGFPE (Arithmetic Exception)"; break;
        case SIGILL:  name = "SIGILL (Illegal Instruction)"; break;
        default: break;
    }
    WriteMinimalCrashFile(name, static_cast<uint64_t>(sig));
    std::signal(sig, SIG_DFL);
    std::raise(sig);
}

#if defined(_WIN32)
LPTOP_LEVEL_EXCEPTION_FILTER g_prevExceptionFilter = nullptr;

LONG WINAPI WindowsUnhandledExceptionFilter(EXCEPTION_POINTERS* ep) {
    const DWORD code = (ep && ep->ExceptionRecord) ? ep->ExceptionRecord->ExceptionCode : 0;
    WriteMinimalCrashFile("Windows Unhandled SEH Exception", static_cast<uint64_t>(code));
    if (g_prevExceptionFilter) {
        return g_prevExceptionFilter(ep);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif

} // namespace

Diagnostics& Diagnostics::Get() {
    static Diagnostics instance;
    return instance;
}

void Diagnostics::RecordHostPresent() {
    const uint64_t now = SteadyNowNs();
    float deltaMs = 0.0f;
    {
        std::lock_guard<std::mutex> lock(m_perfMutex);
        if (m_lastPresentNs != 0 && now > m_lastPresentNs) {
            deltaMs = static_cast<float>(static_cast<double>(now - m_lastPresentNs) / 1e6);
        }
        m_lastPresentNs = now;
    }
    if (deltaMs > 0.0f && deltaMs < 2000.0f) {
        RecordFrameDeltaMs(deltaMs);
    }
}

void Diagnostics::RecordFrameDeltaMs(float deltaMs) {
    if (deltaMs <= 0.0f) return;
    std::lock_guard<std::mutex> lock(m_perfMutex);
    m_ring[m_ringWriteIdx] = deltaMs;
    m_ringWriteIdx = (m_ringWriteIdx + 1) % PerfSnapshot::kHistorySize;
    if (m_ringCount < PerfSnapshot::kHistorySize) {
        ++m_ringCount;
    }
    ++m_totalFrames;
    if (deltaMs > 22.0f) {
        ++m_jankFrames;
    }
}

PerfSnapshot Diagnostics::GetPerfSnapshot() const {
    PerfSnapshot snap;
    std::vector<float> sorted;
    {
        std::lock_guard<std::mutex> lock(m_perfMutex);
        snap.sampleCount = m_ringCount;
        snap.totalFrames = m_totalFrames;
        snap.jankFrames = m_jankFrames;
        if (m_ringCount == 0) return snap;

        const size_t oldest = (m_ringCount == PerfSnapshot::kHistorySize) ? m_ringWriteIdx : 0;
        double sum = 0.0;
        float minV = m_ring[oldest];
        float maxV = m_ring[oldest];
        sorted.reserve(m_ringCount);

        for (size_t i = 0; i < m_ringCount; ++i) {
            const float v = m_ring[(oldest + i) % PerfSnapshot::kHistorySize];
            snap.orderedHistoryMs[i] = v;
            sorted.push_back(v);
            sum += static_cast<double>(v);
            if (v < minV) minV = v;
            if (v > maxV) maxV = v;
        }
        snap.lastFrameMs = sorted.back();
        snap.avgFrameMs = static_cast<float>(sum / static_cast<double>(m_ringCount));
        snap.minFrameMs = minV;
        snap.maxFrameMs = maxV;
    }

    std::sort(sorted.begin(), sorted.end());
    const size_t n = sorted.size();
    const size_t p99Idx = std::min(
        n - 1,
        static_cast<size_t>(std::ceil(static_cast<double>(n - 1) * 0.99)));
    snap.p99FrameMs = sorted[p99Idx];

    // 1% low FPS: mean of the slowest ceil(1%) of frames in the window.
    const size_t slowCount = std::max<size_t>(1, (n + 99) / 100);
    double slowSum = 0.0;
    for (size_t i = n - slowCount; i < n; ++i) {
        slowSum += static_cast<double>(sorted[i]);
    }
    const float slowAvgMs = static_cast<float>(slowSum / static_cast<double>(slowCount));

    snap.avgFps = (snap.avgFrameMs > 0.001f) ? (1000.0f / snap.avgFrameMs) : 0.0f;
    snap.onePercentLowFps = (slowAvgMs > 0.001f) ? (1000.0f / slowAvgMs) : 0.0f;
    return snap;
}

void Diagnostics::UpdateBreadcrumb(const GuestBreadcrumb& crumb) {
    m_crumbFrame.store(crumb.frameCount, std::memory_order_relaxed);
    const uint32_t packed = static_cast<uint32_t>(crumb.gameMode) |
                            (static_cast<uint32_t>(crumb.subMode) << 8) |
                            (static_cast<uint32_t>(crumb.areaId) << 16) |
                            (static_cast<uint32_t>(crumb.roomId) << 24);
    m_crumbPackedState.store(packed, std::memory_order_relaxed);
    m_crumbPc.store(crumb.guestPc, std::memory_order_relaxed);
}

GuestBreadcrumb Diagnostics::GetBreadcrumb() const {
    GuestBreadcrumb c;
    c.frameCount = m_crumbFrame.load(std::memory_order_relaxed);
    const uint32_t packed = m_crumbPackedState.load(std::memory_order_relaxed);
    c.gameMode = static_cast<uint8_t>(packed & 0xFFu);
    c.subMode = static_cast<uint8_t>((packed >> 8) & 0xFFu);
    c.areaId = static_cast<uint8_t>((packed >> 16) & 0xFFu);
    c.roomId = static_cast<uint8_t>((packed >> 24) & 0xFFu);
    c.guestPc = m_crumbPc.load(std::memory_order_relaxed);
    return c;
}

void Diagnostics::SetBuildAndRomInfo(std::string romSha1, std::string exeDir) {
    m_romSha1 = std::move(romSha1);
    m_exeDir = std::move(exeDir);
}

void Diagnostics::InstallCrashHandlers(const std::filesystem::path& crashLogPath) {
    m_crashLogPath = crashLogPath;
    const std::string s = crashLogPath.string();
    const size_t copyLen = std::min(s.size(), kMaxCrashPath - 1);
    std::memcpy(g_crashLogPathBuf, s.data(), copyLen);
    g_crashLogPathBuf[copyLen] = '\0';

    std::signal(SIGSEGV, SignalCrashHandler);
    std::signal(SIGABRT, SignalCrashHandler);
    std::signal(SIGFPE, SignalCrashHandler);
    std::signal(SIGILL, SignalCrashHandler);
#if defined(_WIN32)
    if (!m_handlersInstalled.load(std::memory_order_acquire)) {
        g_prevExceptionFilter = SetUnhandledExceptionFilter(WindowsUnhandledExceptionFilter);
    }
#endif
    m_handlersInstalled.store(true, std::memory_order_release);
}

void Diagnostics::UninstallCrashHandlers() {
    if (!m_handlersInstalled.load(std::memory_order_acquire)) return;
    std::signal(SIGSEGV, SIG_DFL);
    std::signal(SIGABRT, SIG_DFL);
    std::signal(SIGFPE, SIG_DFL);
    std::signal(SIGILL, SIG_DFL);
#if defined(_WIN32)
    SetUnhandledExceptionFilter(g_prevExceptionFilter);
    g_prevExceptionFilter = nullptr;
#endif
    m_handlersInstalled.store(false, std::memory_order_release);
}

bool Diagnostics::WriteDiagnosticReport(const std::filesystem::path& outputPath,
                                        const std::string& reason) const {
    std::error_code ec;
    if (outputPath.has_parent_path()) {
        std::filesystem::create_directories(outputPath.parent_path(), ec);
    }

    std::ofstream ofs(outputPath);
    if (!ofs.is_open()) return false;

    const auto& cfg = config::ConfigSystem::Get().GetConfig();
    const PerfSnapshot perf = GetPerfSnapshot();
    const GuestBreadcrumb crumb = GetBreadcrumb();
    const SteamDeckInfo deck = AccessibilityAndDeck::DetectSteamDeck(
        cfg.display.windowWidth, cfg.display.windowHeight);
    const auto accTel = AccessibilityAndDeck::Get().GetTelemetry();
    const auto ach = gameplay::AchievementSystem::Get().GetSummary();
    const auto mods = mods::ModManager::Get().GetStatus();
    const auto aud = audio::AudioSystem::Get().GetStatusSnapshot();
    const auto interp = graphics::FrameInterpolation::Get().GetStatus();

    ofs << "========================================================\n"
        << "  AriaRecomp Diagnostic & Performance Report\n"
        << "========================================================\n"
        << "Timestamp (UTC): " << CurrentIsoUtcTime() << "\n"
        << "Trigger Reason:  " << reason << "\n"
        << "ROM SHA-1:       " << (m_romSha1.empty() ? "(unset)" : m_romSha1) << "\n"
        << "Executable Dir:  " << (m_exeDir.empty() ? "(unset)" : m_exeDir) << "\n"
        << "Platform:        " << (deck.isSteamDeck ? "Steam Deck" : "Desktop PC")
        << " (" << deck.detectionReason << ")\n\n"
        << "[Guest State]\n"
        << "Frame:           " << crumb.frameCount << "\n"
        << "GameMode:        " << static_cast<int>(crumb.gameMode)
        << "  SubMode: " << static_cast<int>(crumb.subMode) << "\n"
        << "Area / Room:     Area " << static_cast<int>(crumb.areaId)
        << ", Room " << static_cast<int>(crumb.roomId) << "\n"
        << "Guest PC:        0x" << std::hex << crumb.guestPc << std::dec << "\n\n"
        << "[Performance Profiler]\n"
        << "Total Frames:    " << perf.totalFrames << " (Samples: " << perf.sampleCount << ")\n"
        << "Avg FPS:         " << perf.avgFps << "  |  1% Low FPS: " << perf.onePercentLowFps << "\n"
        << "Frame Time (ms): last=" << perf.lastFrameMs
        << " avg=" << perf.avgFrameMs
        << " min=" << perf.minFrameMs
        << " max=" << perf.maxFrameMs
        << " p99=" << perf.p99FrameMs << "\n"
        << "Jank (>22ms):    " << perf.jankFrames << "\n"
        << "Interpolation:   " << (interp.enabled ? "ON" : "OFF")
        << " (" << interp.targetRefreshRate << " Hz, snaps=" << interp.discontinuitySnaps << ")\n\n"
        << "[Accessibility]\n"
        << "UI Scale:        " << cfg.accessibility.uiScale
        << "  Text Scale: " << cfg.accessibility.textScale << "\n"
        << "Reduce Flashing: " << (cfg.accessibility.reduceFlashing ? "ON" : "OFF")
        << " (damped=" << accTel.flashesDamped << ")\n"
        << "Reduce Shake:    " << (cfg.accessibility.reduceScreenShake ? "ON" : "OFF")
        << " (suppressed=" << accTel.shakesSuppressed << ")\n"
        << "High Contrast:   " << (cfg.accessibility.highContrastMode ? "ON" : "OFF") << "\n"
        << "Hold-to-Turbo:   " << (cfg.accessibility.holdToTurbo ? "ON" : "OFF")
        << " (pulses=" << accTel.turboPulsesInjected << ")\n\n"
        << "[Subsystems]\n"
        << "Audio:           mode=" << static_cast<int>(aud.mode)
        << " song=" << aud.currentSongId
        << " codec=" << (aud.activeTrackCodec.empty() ? "GBA" : aud.activeTrackCodec) << "\n"
        << "Mods (P6):       enabled=" << (mods.enabled ? "true" : "false")
        << " active=" << mods.activeCount << "/" << mods.discoveredCount << "\n";
    const auto hd = aria::graphics::HdAssetPackManager::Get().GetSummary();
    ofs << "HD Packs (P7):   enabled=" << (hd.enabled ? "true" : "false")
        << " pack=" << (hd.activePackId.empty() ? "none" : hd.activePackId)
        << " textures=" << hd.loadedTextureCount
        << " totalQuads=" << hd.totalQuadsRendered << "\n"
        << "Achievements:    " << ach.unlockedCount << "/" << ach.totalCount
        << " (" << ach.unlockedPoints << "/" << ach.totalPoints << " pts)"
        << (ach.blockedByCheats ? " [PAUSED: CHEATS ON]" : "") << "\n";

    return static_cast<bool>(ofs);
}

void Diagnostics::Reset() {
    {
        std::lock_guard<std::mutex> lock(m_perfMutex);
        m_ring.fill(0.0f);
        m_ringWriteIdx = 0;
        m_ringCount = 0;
        m_totalFrames = 0;
        m_jankFrames = 0;
        m_lastPresentNs = 0;
    }
    m_crumbFrame.store(0, std::memory_order_relaxed);
    m_crumbPackedState.store(0, std::memory_order_relaxed);
    m_crumbPc.store(0, std::memory_order_relaxed);
}

} // namespace aria::platform
