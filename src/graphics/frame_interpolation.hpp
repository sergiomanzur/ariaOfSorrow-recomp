#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "symbols/cvaos_symbols.hpp"

namespace aria::graphics {

// Exact GBA frame duration: 280,896 cycles / 16,777,216 Hz = 16.7427063 ms (59.7275 Hz).
constexpr double kGbaLogicPeriodNs = 16742706.3;

struct EntityMotionSample {
    uint32_t updateFunc = 0;
    uint8_t enemyId = 0;
    bool active = false;
    bool hidden = false;
    float posX = 0.0f; // 16.16 fixed-point decoded to float pixels
    float posY = 0.0f;
    float velX = 0.0f;
    float velY = 0.0f;
};

struct CameraLayerSample {
    float xPos = 0.0f; // 16.16 fixed-point decoded to float pixels
    float yPos = 0.0f;
    float xVel = 0.0f;
    float yVel = 0.0f;
    uint16_t pixelWidth = 0;
    uint16_t pixelHeight = 0;
};

struct Vec2f {
    float x = 0.0f;
    float y = 0.0f;
};

struct InterpolationStatus {
    bool enabled = false;
    int targetRefreshRate = 60;
    float currentAlpha = 1.0f;
    size_t trackedActiveEntities = 0;
    size_t movingEntities = 0;
    uint64_t ticksCaptured = 0;
    uint64_t discontinuitySnaps = 0;
    Vec2f bg1CameraDelta{0.0f, 0.0f};
};

// Sub-frame 120/144/240+ Hz interpolation engine for Castlevania: Aria of Sorrow.
// Captures exact 16.16 fixed-point positions of entityData[0..0xCF] and
// bgInfo[0..3] on every 59.73 Hz logic tick, detects room/mode/respawn/teleport
// discontinuities automatically, and provides smooth sub-pixel interpolated
// coordinates at any host presentation phase alpha in [0, 1].
class FrameInterpolation {
public:
    static constexpr size_t kEntitySlots = aria::symbols::cvaos_us::EntitySlots::RESERVED_FIRST; // 0xD0 = 208
    static constexpr size_t kBgLayerCount = 4;
    static constexpr float kDiscontinuityThresholdPx = 32.0f;

    static FrameInterpolation& Get();

    void SetEnabled(bool enabled, int targetRefreshRate = 120);
    bool IsEnabled() const { return m_enabled && m_targetRefreshRate > 60; }
    int GetTargetRefreshRate() const { return m_targetRefreshRate; }

    // Capture a 60 Hz GBA logic tick snapshot from EWRAM.
    // Pass hostTimestampNs == 0 to automatically query std::chrono::steady_clock.
    void CaptureLogicTick(const uint8_t* ewram, size_t ewramSize, uint64_t hostTimestampNs = 0);

    // Compute normalized sub-frame phase alpha in [0.0, 1.0] for the current host time.
    // Returns 1.0 when interpolation is disabled or on a discontinuity frame.
    float ComputeAlpha(uint64_t hostNowNs = 0) const;

    // Interpolated entity screen position (float pixels) at phase alpha in [0, 1].
    bool GetInterpolatedEntityPos(size_t slot, float alpha, Vec2f& outPos) const;

    // Sub-pixel delta relative to the integer GBA position on the current tick
    // (interpPos - currPos), useful for shifting overlays & sprites smoothly.
    Vec2f GetEntitySubframeOffset(size_t slot, float alpha) const;

    // Interpolated BG camera scroll (bgIdx 0..3) at phase alpha in [0, 1].
    Vec2f GetInterpolatedCamera(size_t bgIdx, float alpha) const;

    // Sub-pixel camera scroll delta relative to the current tick (interpCam - currCam).
    Vec2f GetCameraSubframeDelta(size_t bgIdx, float alpha) const;

    bool IsDiscontinuityFrame() const { return m_discontinuityFrame; }

    InterpolationStatus GetStatus(uint64_t hostNowNs = 0) const;
    void Reset();

private:
    FrameInterpolation() = default;

    static uint64_t NowNs();
    static float Fixed16ToFloat(int32_t raw);

    bool m_enabled = false;
    int m_targetRefreshRate = 60;
    bool m_hasPrev = false;
    bool m_discontinuityFrame = true;

    uint8_t m_prevGameMode = 0xFF;
    uint8_t m_prevSubMode = 0xFF;
    uint8_t m_prevArea = 0xFF;
    uint8_t m_prevRoom = 0xFF;

    uint64_t m_lastTickNs = 0;
    uint64_t m_ticksCaptured = 0;
    uint64_t m_discontinuitySnaps = 0;

    std::array<EntityMotionSample, kEntitySlots> m_prevEntities{};
    std::array<EntityMotionSample, kEntitySlots> m_currEntities{};
    std::array<bool, kEntitySlots> m_entityCanInterp{};

    std::array<CameraLayerSample, kBgLayerCount> m_prevBg{};
    std::array<CameraLayerSample, kBgLayerCount> m_currBg{};
    std::array<bool, kBgLayerCount> m_bgCanInterp{};
};

} // namespace aria::graphics
