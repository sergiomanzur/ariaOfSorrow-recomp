#include "graphics/frame_interpolation.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

namespace aria::graphics {
namespace {

using namespace aria::symbols::cvaos_us;

int32_t ReadS32(const uint8_t* p) {
    int32_t v = 0;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

uint32_t ReadU32(const uint8_t* p) {
    uint32_t v = 0;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

uint16_t ReadU16(const uint8_t* p) {
    uint16_t v = 0;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

} // namespace

FrameInterpolation& FrameInterpolation::Get() {
    static FrameInterpolation instance;
    return instance;
}

uint64_t FrameInterpolation::NowNs() {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(now).count());
}

float FrameInterpolation::Fixed16ToFloat(int32_t raw) {
    return static_cast<float>(raw) / 65536.0f;
}

void FrameInterpolation::SetEnabled(bool enabled, int targetRefreshRate) {
    const bool wasEnabled = m_enabled;
    m_enabled = enabled;
    m_targetRefreshRate = std::clamp(targetRefreshRate, 60, 240);
    if (!m_enabled || (m_enabled && !wasEnabled)) {
        m_hasPrev = false;
        m_discontinuityFrame = true;
    }
}

void FrameInterpolation::CaptureLogicTick(const uint8_t* ewram, size_t ewramSize, uint64_t hostTimestampNs) {
    if (!ewram || ewramSize < Ewram::BG_INFO_BASE + kBgLayerCount * Ewram::BG_LAYER_SIZE) {
        return;
    }

    const uint64_t ts = (hostTimestampNs != 0) ? hostTimestampNs : NowNs();
    const uint8_t gameMode = ewram[Ewram::GAME_MODE];
    const uint8_t subMode = ewram[Ewram::SUB_MODE];
    const uint8_t area = ewram[Ewram::CURRENT_AREA];
    const uint8_t room = ewram[Ewram::CURRENT_ROOM];
    const bool paused = (ewram[Ewram::PAUSED_FLAGS] & 0x01u) != 0;

    // Shift previous <- current
    m_prevEntities = m_currEntities;
    m_prevBg = m_currBg;

    const bool globalDiscontinuity =
        !m_hasPrev ||
        gameMode != m_prevGameMode ||
        subMode != m_prevSubMode ||
        area != m_prevArea ||
        room != m_prevRoom ||
        gameMode != static_cast<uint8_t>(TopGameMode::InGame) ||
        subMode != static_cast<uint8_t>(InGameSubMode::Playing) ||
        paused;

    // Read bgInfo[0..3] (struct BgLayerState, ewram.h:978)
    for (size_t i = 0; i < kBgLayerCount; ++i) {
        const uint8_t* bgPtr = ewram + Ewram::BG_INFO_BASE + i * Ewram::BG_LAYER_SIZE;
        CameraLayerSample& dst = m_currBg[i];
        dst.xPos = Fixed16ToFloat(ReadS32(bgPtr + 0x04));
        dst.yPos = Fixed16ToFloat(ReadS32(bgPtr + 0x08));
        dst.xVel = Fixed16ToFloat(ReadS32(bgPtr + 0x0C));
        dst.yVel = Fixed16ToFloat(ReadS32(bgPtr + 0x10));
        dst.pixelWidth = ReadU16(bgPtr + 0x14);
        dst.pixelHeight = ReadU16(bgPtr + 0x16);

        if (globalDiscontinuity) {
            m_bgCanInterp[i] = false;
        } else {
            const float dx = std::fabs(dst.xPos - m_prevBg[i].xPos);
            const float dy = std::fabs(dst.yPos - m_prevBg[i].yPos);
            m_bgCanInterp[i] = (dx <= kDiscontinuityThresholdPx && dy <= kDiscontinuityThresholdPx);
        }
    }

    // Read entityData[0..0xCF] (struct EwramData_EntityData, ewram.h:854)
    for (size_t slot = 0; slot < kEntitySlots; ++slot) {
        const uint8_t* ePtr = ewram + Ewram::ENTITY_ARRAY + slot * Ewram::ENTITY_SIZE;
        EntityMotionSample& dst = m_currEntities[slot];
        dst.updateFunc = ReadU32(ePtr + EntityOffsets::UPDATE_FUNC);
        dst.enemyId = ePtr[EntityOffsets::ENEMY_ID];
        const uint8_t rf0 = ePtr[EntityOffsets::RENDER_FLAGS_0];
        const uint8_t rf1 = ePtr[EntityOffsets::RENDER_FLAGS_1];
        const bool deleteReq = (rf1 & 0x08u) != 0;
        dst.hidden = (rf0 & 0x20u) != 0;
        dst.active = (dst.updateFunc != 0) && !deleteReq;
        dst.posX = Fixed16ToFloat(ReadS32(ePtr + EntityOffsets::POS_X));
        dst.posY = Fixed16ToFloat(ReadS32(ePtr + EntityOffsets::POS_Y));
        dst.velX = Fixed16ToFloat(ReadS32(ePtr + EntityOffsets::VEL_X));
        dst.velY = Fixed16ToFloat(ReadS32(ePtr + EntityOffsets::VEL_Y));

        if (globalDiscontinuity) {
            m_entityCanInterp[slot] = false;
        } else {
            const EntityMotionSample& prev = m_prevEntities[slot];
            const bool sameEntity =
                dst.active && prev.active &&
                dst.updateFunc == prev.updateFunc &&
                dst.enemyId == prev.enemyId;
            if (!sameEntity) {
                m_entityCanInterp[slot] = false;
            } else {
                const float dx = std::fabs(dst.posX - prev.posX);
                const float dy = std::fabs(dst.posY - prev.posY);
                m_entityCanInterp[slot] =
                    (dx <= kDiscontinuityThresholdPx && dy <= kDiscontinuityThresholdPx);
            }
        }
    }

    if (globalDiscontinuity) {
        m_prevEntities = m_currEntities;
        m_prevBg = m_currBg;
        ++m_discontinuitySnaps;
    }

    m_discontinuityFrame = globalDiscontinuity;
    m_prevGameMode = gameMode;
    m_prevSubMode = subMode;
    m_prevArea = area;
    m_prevRoom = room;
    m_hasPrev = true;
    m_lastTickNs = ts;
    ++m_ticksCaptured;
}

float FrameInterpolation::ComputeAlpha(uint64_t hostNowNs) const {
    if (!IsEnabled() || !m_hasPrev || m_discontinuityFrame) {
        return 1.0f;
    }
    const uint64_t now = (hostNowNs != 0) ? hostNowNs : NowNs();
    if (now <= m_lastTickNs) return 0.0f;
    const double elapsed = static_cast<double>(now - m_lastTickNs);
    const double rawAlpha = elapsed / kGbaLogicPeriodNs;
    return static_cast<float>(std::clamp(rawAlpha, 0.0, 1.0));
}

bool FrameInterpolation::GetInterpolatedEntityPos(size_t slot, float alpha, Vec2f& outPos) const {
    if (slot >= kEntitySlots || !m_currEntities[slot].active) return false;
    const float a = IsEnabled() ? std::clamp(alpha, 0.0f, 1.0f) : 1.0f;
    if (!m_entityCanInterp[slot] || a >= 0.9999f) {
        outPos.x = m_currEntities[slot].posX;
        outPos.y = m_currEntities[slot].posY;
        return true;
    }
    const EntityMotionSample& prev = m_prevEntities[slot];
    const EntityMotionSample& curr = m_currEntities[slot];
    outPos.x = prev.posX + (curr.posX - prev.posX) * a;
    outPos.y = prev.posY + (curr.posY - prev.posY) * a;
    return true;
}

Vec2f FrameInterpolation::GetEntitySubframeOffset(size_t slot, float alpha) const {
    Vec2f interp{};
    if (!IsEnabled() || !GetInterpolatedEntityPos(slot, alpha, interp)) {
        return {0.0f, 0.0f};
    }
    return {interp.x - m_currEntities[slot].posX, interp.y - m_currEntities[slot].posY};
}

Vec2f FrameInterpolation::GetInterpolatedCamera(size_t bgIdx, float alpha) const {
    if (bgIdx >= kBgLayerCount) return {0.0f, 0.0f};
    const float a = IsEnabled() ? std::clamp(alpha, 0.0f, 1.0f) : 1.0f;
    if (!m_bgCanInterp[bgIdx] || a >= 0.9999f) {
        return {m_currBg[bgIdx].xPos, m_currBg[bgIdx].yPos};
    }
    return {
        m_prevBg[bgIdx].xPos + (m_currBg[bgIdx].xPos - m_prevBg[bgIdx].xPos) * a,
        m_prevBg[bgIdx].yPos + (m_currBg[bgIdx].yPos - m_prevBg[bgIdx].yPos) * a,
    };
}

Vec2f FrameInterpolation::GetCameraSubframeDelta(size_t bgIdx, float alpha) const {
    if (!IsEnabled() || bgIdx >= kBgLayerCount || !m_bgCanInterp[bgIdx]) {
        return {0.0f, 0.0f};
    }
    const Vec2f interp = GetInterpolatedCamera(bgIdx, alpha);
    return {interp.x - m_currBg[bgIdx].xPos, interp.y - m_currBg[bgIdx].yPos};
}

InterpolationStatus FrameInterpolation::GetStatus(uint64_t hostNowNs) const {
    InterpolationStatus s;
    s.enabled = IsEnabled();
    s.targetRefreshRate = m_targetRefreshRate;
    s.currentAlpha = ComputeAlpha(hostNowNs);
    s.ticksCaptured = m_ticksCaptured;
    s.discontinuitySnaps = m_discontinuitySnaps;
    for (size_t i = 0; i < kEntitySlots; ++i) {
        if (m_currEntities[i].active) {
            ++s.trackedActiveEntities;
            if (m_entityCanInterp[i] &&
                (std::fabs(m_currEntities[i].posX - m_prevEntities[i].posX) > 0.01f ||
                 std::fabs(m_currEntities[i].posY - m_prevEntities[i].posY) > 0.01f)) {
                ++s.movingEntities;
            }
        }
    }
    if (m_bgCanInterp[1]) {
        s.bg1CameraDelta = {
            m_currBg[1].xPos - m_prevBg[1].xPos,
            m_currBg[1].yPos - m_prevBg[1].yPos,
        };
    }
    return s;
}

void FrameInterpolation::Reset() {
    m_hasPrev = false;
    m_discontinuityFrame = true;
    m_prevGameMode = 0xFF;
    m_prevSubMode = 0xFF;
    m_prevArea = 0xFF;
    m_prevRoom = 0xFF;
    m_lastTickNs = 0;
    m_ticksCaptured = 0;
    m_discontinuitySnaps = 0;
    m_prevEntities = {};
    m_currEntities = {};
    m_entityCanInterp = {};
    m_prevBg = {};
    m_currBg = {};
    m_bgCanInterp = {};
}

} // namespace aria::graphics
