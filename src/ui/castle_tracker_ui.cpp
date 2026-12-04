#include "ui/castle_tracker_ui.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_set>
#include <vector>

#include <imgui.h>

#include "config/config_system.hpp"
#include "gameplay/castle_tracker.hpp"
#include "gameplay/practice_randomizer.hpp"
#include "platform/accessibility_deck.hpp"
#include "ui/settings_rows.hpp"

namespace aria::ui {
namespace {

using namespace aria::gameplay;

enum class MapFilterMode : int {
    All = 0,
    MissingCells = 1,
    MissingSouls = 2,
    UncollectedPickups = 3,
    Bosses = 4,
    SaveAndWarp = 5
};

struct CastleTrackerUiState {
    CastleProgressSnapshot snapshot;
    uint64_t evalCounter = 0;

    // Camera state (cell space)
    float zoom = 10.5f; // pixels per map cell
    float panX = 0.0f;  // pixel offset relative to canvas center
    float panY = 0.0f;
    bool cameraInitialized = false;
    bool showChaoticRealm = false;

    // Drag detection
    bool isDragging = false;
    ImVec2 dragStartMouse{0.0f, 0.0f};
    float dragStartPanX = 0.0f;
    float dragStartPanY = 0.0f;
    bool dragMoved = false;

    // Selection & cross-highlighting
    int selectedRoomIndex = -1;
    MapFilterMode filterMode = MapFilterMode::All;
    std::string highlightLabel;
    std::unordered_set<int> highlightedRooms;

    // Inspector search & sub-filters
    char soulSearch[64] = "";
    int soulTypeFilter = -1; // -1=All, 0=Red, 1=Blue, 2=Yellow, 3=Ability
    bool soulMissingOnly = false;

    char bestiarySearch[64] = "";
    int bestiaryFilter = 0; // 0=All, 1=Undefeated, 2=MissingSoul, 3=MissingDrops, 4=Bosses

    char pickupSearch[64] = "";
    int pickupFilter = 1; // 0=All, 1=MissingOnly, 2=Normal, 3=HardMode, 4=SoulContainers
};

CastleTrackerUiState& UiState() {
    static CastleTrackerUiState st;
    return st;
}

bool ContainsCaseInsensitive(const std::string& haystack, const char* needle) {
    if (!needle || needle[0] == '\0') return true;
    const size_t nLen = std::strlen(needle);
    if (nLen > haystack.size()) return false;
    for (size_t i = 0; i + nLen <= haystack.size(); ++i) {
        bool match = true;
        for (size_t j = 0; j < nLen; ++j) {
            if (std::tolower(static_cast<unsigned char>(haystack[i + j])) !=
                std::tolower(static_cast<unsigned char>(needle[j]))) {
                match = false;
                break;
            }
        }
        if (match) return true;
    }
    return false;
}

// Distinct Gothic jewel-tone palette per Castle Area (0..11)
ImVec4 AreaBaseColor(uint8_t areaId) {
    switch (areaId) {
        case 0:  return ImVec4(0.24f, 0.48f, 0.78f, 1.0f); // Castle Corridor (steel blue)
        case 1:  return ImVec4(0.38f, 0.36f, 0.80f, 1.0f); // Chapel (royal indigo)
        case 2:  return ImVec4(0.68f, 0.52f, 0.28f, 1.0f); // Study (parchment amber)
        case 3:  return ImVec4(0.74f, 0.28f, 0.44f, 1.0f); // Dance Hall (velvet crimson)
        case 4:  return ImVec4(0.68f, 0.36f, 0.64f, 1.0f); // Inner Quarters (plum rose)
        case 5:  return ImVec4(0.24f, 0.66f, 0.44f, 1.0f); // Floating Garden (emerald)
        case 6:  return ImVec4(0.76f, 0.56f, 0.24f, 1.0f); // Clock Tower (aged bronze)
        case 7:  return ImVec4(0.18f, 0.58f, 0.66f, 1.0f); // Underground Reservoir (deep teal)
        case 8:  return ImVec4(0.74f, 0.40f, 0.24f, 1.0f); // The Arena (terracotta)
        case 9:  return ImVec4(0.56f, 0.44f, 0.84f, 1.0f); // Top Floor (imperial violet)
        case 10: return ImVec4(0.18f, 0.70f, 0.72f, 1.0f); // Forbidden Area (glacial cyan)
        case 11: return ImVec4(0.52f, 0.22f, 0.74f, 1.0f); // Chaotic Realm (void purple)
        default: return ImVec4(0.45f, 0.45f, 0.50f, 1.0f);
    }
}

ImVec4 SoulColor(uint8_t soulType) {
    switch (soulType) {
        case 0: return ImVec4(1.00f, 0.36f, 0.36f, 1.0f); // Red (Bullet)
        case 1: return ImVec4(0.38f, 0.68f, 1.00f, 1.0f); // Blue (Guardian)
        case 2: return ImVec4(0.98f, 0.86f, 0.28f, 1.0f); // Yellow (Enchant)
        case 3: return ImVec4(0.78f, 0.82f, 0.88f, 1.0f); // Ability (Silver/Gray)
        default: return ImVec4(0.75f, 0.75f, 0.75f, 1.0f);
    }
}

const char* SoulShortTag(uint8_t soulType) {
    switch (soulType) {
        case 0: return "R";
        case 1: return "B";
        case 2: return "Y";
        case 3: return "A";
        default: return "?";
    }
}

ImU32 ToCol32(const ImVec4& c, float scale = 1.0f, float alpha = 1.0f) {
    return ImGui::ColorConvertFloat4ToU32(ImVec4(
        std::clamp(c.x * scale, 0.0f, 1.0f),
        std::clamp(c.y * scale, 0.0f, 1.0f),
        std::clamp(c.z * scale, 0.0f, 1.0f),
        std::clamp(alpha, 0.0f, 1.0f)));
}

void CenterCameraOnCell(CastleTrackerUiState& st, float cellX, float cellY) {
    // Center around cellX, cellY relative to map center (32, 17.5)
    st.panX = (32.0f - cellX) * st.zoom;
    st.panY = (17.5f - cellY) * st.zoom;
}

void HighlightRoomsAndFocus(CastleTrackerUiState& st, const CastleTracker& tracker,
                            const std::string& label, const std::vector<int>& rooms) {
    st.highlightLabel = label;
    st.highlightedRooms.clear();
    for (int rIdx : rooms) {
        st.highlightedRooms.insert(rIdx);
    }
    if (!rooms.empty()) {
        const auto& allRooms = tracker.GetRooms();
        const int firstIdx = rooms.front();
        if (firstIdx >= 0 && firstIdx < static_cast<int>(allRooms.size())) {
            st.selectedRoomIndex = firstIdx;
            const auto& rm = allRooms[static_cast<size_t>(firstIdx)];
            if (rm.onMainCastleMap) {
                const float cx = 0.5f * static_cast<float>(rm.minX + rm.maxX + 1);
                const float cy = 0.5f * static_cast<float>(rm.minY + rm.maxY + 1);
                CenterCameraOnCell(st, cx, cy);
            } else {
                st.showChaoticRealm = true;
            }
        }
    }
}

bool RoomMatchesFilter(const CastleRoomInfo& room, const RoomLiveState& live, MapFilterMode mode) {
    switch (mode) {
        case MapFilterMode::All:                return true;
        case MapFilterMode::MissingCells:       return live.totalCells > 0 && live.visitedCells < live.totalCells;
        case MapFilterMode::MissingSouls:       return live.missingSoulEnemies > 0;
        case MapFilterMode::UncollectedPickups: return live.uncollectedPickups > 0;
        case MapFilterMode::Bosses:             return room.isBossRoom;
        case MapFilterMode::SaveAndWarp:        return room.isSaveRoom || room.isWarpRoom;
    }
    return true;
}

void DrawCompletionPill(const char* label, const char* value, float ratio, const ImVec4& col) {
    ImGui::BeginGroup();
    ImGui::TextColored(col, "%s", label);
    ImGui::SameLine(0.0f, 4.0f);
    ImGui::Text("%s", value);
    ImGui::PushStyleColor(ImGuiCol_PlotHistogram, col);
    ImGui::ProgressBar(std::clamp(ratio, 0.0f, 1.0f), ImVec2(108.0f, 5.0f), "");
    ImGui::PopStyleColor();
    ImGui::EndGroup();
}

void DrawInteractiveMapCanvas(CastleTrackerUiState& st,
                              const CastleTracker& tracker,
                              const CastleProgressSnapshot& snap,
                              const aria::config::GameplayConfig& gcfg,
                              float canvasWidth,
                              float canvasHeight) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 canvasPos = ImGui::GetCursorScreenPos();
    const ImVec2 canvasSize(std::max(220.0f, canvasWidth), std::max(200.0f, canvasHeight));
    const ImVec2 canvasMax(canvasPos.x + canvasSize.x, canvasPos.y + canvasSize.y);

    if (!st.cameraInitialized) {
        // Fit full 64x35 castle neatly inside the initial canvas
        const float fitX = (canvasSize.x - 24.0f) / static_cast<float>(kCastleMapWidth);
        const float fitY = (canvasSize.y - 24.0f) / static_cast<float>(kCastleMapHeight);
        st.zoom = std::clamp(std::min(fitX, fitY), 6.0f, 18.0f);
        st.panX = 0.0f;
        st.panY = 0.0f;
        st.cameraInitialized = true;
    }

    // Background & crisp Gothic frame
    dl->AddRectFilled(canvasPos, canvasMax, IM_COL32(10, 12, 18, 255), 4.0f);
    dl->AddRect(canvasPos, canvasMax, IM_COL32(75, 86, 118, 220), 4.0f, 0, 1.5f);

    // Interactive invisible button covering canvas
    ImGui::InvisibleButton("##CastleMapCanvas", canvasSize,
                           ImGuiButtonFlags_MouseButtonLeft |
                           ImGuiButtonFlags_MouseButtonRight |
                           ImGuiButtonFlags_MouseButtonMiddle);
    const bool hovered = ImGui::IsItemHovered();
    const ImGuiIO& io = ImGui::GetIO();

    // Map origin (cell 0,0 screen pos)
    const float centerX = canvasPos.x + canvasSize.x * 0.5f + st.panX;
    const float centerY = canvasPos.y + canvasSize.y * 0.5f + st.panY;

    // Mouse-wheel zoom centered on mouse cursor
    if (hovered && std::fabs(io.MouseWheel) > 0.01f) {
        const float oldZoom = st.zoom;
        const float newZoom = std::clamp(oldZoom * (io.MouseWheel > 0.0f ? 1.18f : 0.85f), 5.5f, 28.0f);
        if (std::fabs(newZoom - oldZoom) > 0.001f) {
            const float mouseCellX = (io.MousePos.x - centerX) / oldZoom + 32.0f;
            const float mouseCellY = (io.MousePos.y - centerY) / oldZoom + 17.5f;
            st.zoom = newZoom;
            st.panX = (io.MousePos.x - (canvasPos.x + canvasSize.x * 0.5f)) - (mouseCellX - 32.0f) * newZoom;
            st.panY = (io.MousePos.y - (canvasPos.y + canvasSize.y * 0.5f)) - (mouseCellY - 17.5f) * newZoom;
        }
    }

    // Pan with drag (left, right, or middle mouse button)
    const bool anyDragBtnDown = ImGui::IsMouseDown(ImGuiMouseButton_Left) ||
                                ImGui::IsMouseDown(ImGuiMouseButton_Right) ||
                                ImGui::IsMouseDown(ImGuiMouseButton_Middle);
    if (hovered && (ImGui::IsMouseClicked(ImGuiMouseButton_Left) ||
                    ImGui::IsMouseClicked(ImGuiMouseButton_Right) ||
                    ImGui::IsMouseClicked(ImGuiMouseButton_Middle))) {
        st.isDragging = true;
        st.dragStartMouse = io.MousePos;
        st.dragStartPanX = st.panX;
        st.dragStartPanY = st.panY;
        st.dragMoved = false;
    }
    if (st.isDragging) {
        if (anyDragBtnDown) {
            const float dx = io.MousePos.x - st.dragStartMouse.x;
            const float dy = io.MousePos.y - st.dragStartMouse.y;
            if (dx * dx + dy * dy > 16.0f) {
                st.dragMoved = true;
                st.panX = st.dragStartPanX + dx;
                st.panY = st.dragStartPanY + dy;
            }
        } else {
            st.isDragging = false;
        }
    }

    // Recompute origin after pan/zoom updates
    const float curCenterX = canvasPos.x + canvasSize.x * 0.5f + st.panX;
    const float curCenterY = canvasPos.y + canvasSize.y * 0.5f + st.panY;
    auto c2s = [&](float cx, float cy) -> ImVec2 {
        return ImVec2(curCenterX + (cx - 32.0f) * st.zoom,
                      curCenterY + (cy - 17.5f) * st.zoom);
    };

    dl->PushClipRect(ImVec2(canvasPos.x + 2.0f, canvasPos.y + 2.0f),
                     ImVec2(canvasMax.x - 2.0f, canvasMax.y - 2.0f), true);

    // Subtle background coordinate grid
    if (st.zoom >= 8.0f) {
        const ImU32 gridCol = IM_COL32(24, 28, 40, 140);
        for (int gx = 0; gx <= kCastleMapWidth; gx += 4) {
            const ImVec2 a = c2s(static_cast<float>(gx), 0.0f);
            const ImVec2 b = c2s(static_cast<float>(gx), static_cast<float>(kCastleMapHeight));
            dl->AddLine(a, b, gridCol, 1.0f);
        }
        for (int gy = 0; gy <= kCastleMapHeight; gy += 4) {
            const ImVec2 a = c2s(0.0f, static_cast<float>(gy));
            const ImVec2 b = c2s(static_cast<float>(kCastleMapWidth), static_cast<float>(gy));
            dl->AddLine(a, b, gridCol, 1.0f);
        }
    }

    const auto& rooms = tracker.GetRooms();
    const float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(ImGui::GetTime()) * 5.2f);
    const bool hasCustomHighlight = !st.highlightedRooms.empty();
    int hoveredRoomIndex = -1;

    // 1. Render all 64x35 main castle cells
    for (int y = 0; y < kCastleMapHeight; ++y) {
        for (int x = 0; x < kCastleMapWidth; ++x) {
            const CastleMapCell& cell = tracker.GetCell(x, y);
            if (!cell.valid) continue;

            const size_t cIdx = static_cast<size_t>(y * kCastleMapWidth + x);
            const bool visited = snap.valid && snap.cellVisited[cIdx] != 0;
            const bool revealedByMap = snap.valid && snap.cellRevealedByMapItem[cIdx] != 0;
            const bool isRoomHighlighted = (cell.roomIndex >= 0 &&
                                            st.highlightedRooms.count(cell.roomIndex) > 0);
            const bool isSelected = (cell.roomIndex >= 0 && cell.roomIndex == st.selectedRoomIndex);

            // Hide unvisited rooms if fog-of-war is enabled (unless revealed by Castle Map item or highlighted)
            if (!visited && !revealedByMap && !gcfg.castleMapShowUnvisited && !isRoomHighlighted && !isSelected) {
                continue;
            }

            const ImVec2 p0 = c2s(static_cast<float>(x), static_cast<float>(y));
            const ImVec2 p1 = c2s(static_cast<float>(x + 1), static_cast<float>(y + 1));
            if (p1.x < canvasPos.x || p0.x > canvasMax.x || p1.y < canvasPos.y || p0.y > canvasMax.y) {
                continue;
            }

            bool matchesFilter = true;
            if (snap.valid && cell.roomIndex >= 0 && cell.roomIndex < static_cast<int>(rooms.size()) &&
                cell.roomIndex < static_cast<int>(snap.rooms.size())) {
                matchesFilter = RoomMatchesFilter(rooms[static_cast<size_t>(cell.roomIndex)],
                                                  snap.rooms[static_cast<size_t>(cell.roomIndex)],
                                                  st.filterMode);
            }

            // Fill color: Save = Red, Warp = Gold, otherwise Area palette
            ImVec4 baseCol = AreaBaseColor(cell.areaId);
            if (cell.isSaveRoom) {
                baseCol = ImVec4(0.88f, 0.16f, 0.22f, 1.0f);
            } else if (cell.isWarpRoom) {
                baseCol = ImVec4(0.92f, 0.74f, 0.16f, 1.0f);
            }

            float brightness = visited ? 0.92f : (revealedByMap ? 0.45f : 0.25f);
            float alpha = visited ? 0.94f : (revealedByMap ? 0.85f : 0.65f);
            if (st.filterMode != MapFilterMode::All && !matchesFilter && !isRoomHighlighted && !isSelected) {
                brightness *= 0.25f;
                alpha *= 0.45f;
            } else if (hasCustomHighlight && !isRoomHighlighted && !isSelected) {
                brightness *= 0.35f;
                alpha *= 0.55f;
            }

            if (isRoomHighlighted) {
                baseCol = ImVec4(0.98f, 0.40f + 0.45f * pulse, 0.18f + 0.60f * pulse, 1.0f);
                brightness = 1.0f;
                alpha = 0.96f;
            }

            dl->AddRectFilled(p0, p1, ToCol32(baseCol, brightness, alpha));

            // Authentic walls, doors, and secret breakable walls (sMapCellEdges)
            const ImU32 wallCol = visited ? IM_COL32(226, 232, 244, 230) : IM_COL32(115, 126, 150, 170);
            const ImU32 doorCol = IM_COL32(120, 235, 255, 220);
            const float wallThick = std::clamp(st.zoom * 0.12f, 1.0f, 2.2f);

            auto drawEdge = [&](MapEdgeKind edge, int16_t secretFlag, ImVec2 a, ImVec2 b) {
                if (edge == MapEdgeKind::Open) return;
                if (edge == MapEdgeKind::Wall) {
                    dl->AddLine(a, b, wallCol, wallThick);
                } else if (edge == MapEdgeKind::Door) {
                    // Draw wall segments on outer thirds with a bright door gap in the middle
                    const ImVec2 m1(a.x + (b.x - a.x) * 0.30f, a.y + (b.y - a.y) * 0.30f);
                    const ImVec2 m2(a.x + (b.x - a.x) * 0.70f, a.y + (b.y - a.y) * 0.70f);
                    dl->AddLine(a, m1, wallCol, wallThick);
                    dl->AddLine(m2, b, wallCol, wallThick);
                    dl->AddLine(m1, m2, doorCol, wallThick);
                } else if (edge == MapEdgeKind::SecretFlag) {
                    bool broken = false;
                    if (snap.valid && secretFlag >= 0 && secretFlag < 256) {
                        broken = (snap.gameFlags[secretFlag >> 5] & (1u << (secretFlag & 31))) != 0u;
                    }
                    if (broken) {
                        dl->AddLine(a, b, doorCol, wallThick);
                    } else if (gcfg.castleMapShowSecretWalls) {
                        const ImU32 secretCol = IM_COL32(255, static_cast<int>(175 + 75 * pulse), 40, 255);
                        dl->AddLine(a, b, secretCol, wallThick + 1.0f);
                    } else {
                        dl->AddLine(a, b, wallCol, wallThick);
                    }
                }
            };

            drawEdge(cell.topEdge,    cell.topSecretFlag,    ImVec2(p0.x, p0.y), ImVec2(p1.x, p0.y));
            drawEdge(cell.leftEdge,   cell.leftSecretFlag,   ImVec2(p0.x, p0.y), ImVec2(p0.x, p1.y));
            drawEdge(cell.bottomEdge, cell.bottomSecretFlag, ImVec2(p0.x, p1.y), ImVec2(p1.x, p1.y));
            drawEdge(cell.rightEdge,  cell.rightSecretFlag,  ImVec2(p1.x, p0.y), ImVec2(p1.x, p1.y));

            if (hovered && io.MousePos.x >= p0.x && io.MousePos.x < p1.x &&
                io.MousePos.y >= p0.y && io.MousePos.y < p1.y) {
                hoveredRoomIndex = cell.roomIndex;
            }
        }
    }

    // 2. Per-room overlay badges (Pickups, Missing Souls, Boss markers, Selection outline)
    for (size_t rIdx = 0; rIdx < rooms.size(); ++rIdx) {
        const auto& rm = rooms[rIdx];
        if (!rm.onMainCastleMap && !st.showChaoticRealm) continue;

        const bool hasLive = snap.valid && rIdx < snap.rooms.size();
        const RoomLiveState live = hasLive ? snap.rooms[rIdx] : RoomLiveState{};
        const bool isHighlighted = (st.highlightedRooms.count(static_cast<int>(rIdx)) > 0);
        const bool isSelected = (static_cast<int>(rIdx) == st.selectedRoomIndex);

        ImVec2 rp0, rp1;
        if (rm.onMainCastleMap) {
            // Skip badges on completely hidden unvisited rooms
            if (live.visitedCells == 0 && !gcfg.castleMapShowUnvisited && !isHighlighted && !isSelected) {
                continue;
            }
            rp0 = c2s(static_cast<float>(rm.minX), static_cast<float>(rm.minY));
            rp1 = c2s(static_cast<float>(rm.maxX + 1), static_cast<float>(rm.maxY + 1));
        } else {
            // Chaotic Realm rooms positioned below main castle (mapY >= 37 in ROM)
            const float ox = static_cast<float>(rm.minX);
            const float oy = static_cast<float>(rm.minY);
            rp0 = c2s(ox, oy);
            rp1 = c2s(static_cast<float>(rm.maxX + 1), static_cast<float>(rm.maxY + 1));

            const ImVec4 col = AreaBaseColor(rm.areaId);
            const bool isCur = (snap.valid && snap.currentRoomIndex == static_cast<int>(rIdx));
            const float alpha = (isHighlighted || isCur || isSelected) ? 0.95f : 0.72f;
            dl->AddRectFilled(rp0, rp1, ToCol32(col, isHighlighted ? 1.15f : 0.78f, alpha));
            dl->AddRect(rp0, rp1, IM_COL32(205, 175, 255, 210), 0.0f, 0, 1.2f);
            if (hovered && io.MousePos.x >= rp0.x && io.MousePos.x < rp1.x &&
                io.MousePos.y >= rp0.y && io.MousePos.y < rp1.y) {
                hoveredRoomIndex = static_cast<int>(rIdx);
            }
        }

        if (rp1.x < canvasPos.x || rp0.x > canvasMax.x || rp1.y < canvasPos.y || rp0.y > canvasMax.y) {
            continue;
        }

        const ImVec2 rMid(0.5f * (rp0.x + rp1.x), 0.5f * (rp0.y + rp1.y));
        const float dotR = std::clamp(st.zoom * 0.24f, 2.2f, 5.2f);

        // Uncollected pickups diamond marker (gold/cyan)
        if (gcfg.castleMapShowPickups && live.uncollectedPickups > 0) {
            const ImVec2 pt(rp1.x - dotR - 1.5f, rp0.y + dotR + 1.5f);
            dl->AddQuadFilled(ImVec2(pt.x, pt.y - dotR),
                              ImVec2(pt.x + dotR, pt.y),
                              ImVec2(pt.x, pt.y + dotR),
                              ImVec2(pt.x - dotR, pt.y),
                              IM_COL32(255, 224, 64, 245));
            dl->AddQuad(ImVec2(pt.x, pt.y - dotR),
                        ImVec2(pt.x + dotR, pt.y),
                        ImVec2(pt.x, pt.y + dotR),
                        ImVec2(pt.x - dotR, pt.y),
                        IM_COL32(20, 16, 10, 220), 1.0f);
        }

        // Missing soul enemy orb marker (magenta)
        if (gcfg.castleMapShowMissingSouls && live.missingSoulEnemies > 0) {
            const ImVec2 pt(rp0.x + dotR + 1.5f, rp1.y - dotR - 1.5f);
            dl->AddCircleFilled(pt, dotR * 0.85f, IM_COL32(255, 72, 210, 240));
            dl->AddCircle(pt, dotR * 0.85f, IM_COL32(20, 10, 25, 220), 0, 1.0f);
        }

        // Boss marker
        if (gcfg.castleMapShowBosses && rm.isBossRoom) {
            const float bR = std::clamp(st.zoom * 0.34f, 3.2f, 7.5f);
            const ImU32 bFill = live.bossDefeated ? IM_COL32(76, 214, 120, 235)
                                                  : IM_COL32(255, 74, 48, 250);
            dl->AddCircleFilled(rMid, bR, bFill);
            dl->AddCircle(rMid, bR, IM_COL32(255, 245, 215, 245), 0, 1.4f);
        }

        // Highlight & Selection borders
        if (isHighlighted) {
            const ImU32 hlCol = IM_COL32(255, static_cast<int>(190 + 65 * pulse), 48, 255);
            dl->AddRect(ImVec2(rp0.x - 1.0f, rp0.y - 1.0f),
                        ImVec2(rp1.x + 1.0f, rp1.y + 1.0f), hlCol, 1.0f, 0, 2.4f);
        }
        if (isSelected) {
            dl->AddRect(ImVec2(rp0.x - 1.5f, rp0.y - 1.5f),
                        ImVec2(rp1.x + 1.5f, rp1.y + 1.5f), IM_COL32(255, 255, 255, 255), 1.0f, 0, 2.2f);
        }
    }

    // 3. Chaotic Realm wing label if shown
    if (st.showChaoticRealm) {
        const ImVec2 lblPos = c2s(1.0f, 35.8f);
        dl->AddText(lblPos, IM_COL32(215, 175, 255, 230), "CHAOTIC REALM (Area 11)");
    }

    // 4. Pulsing live Player Marker
    if (snap.valid && snap.inGame) {
        const ImVec2 pCenter = c2s(static_cast<float>(snap.playerCellX) + 0.5f,
                                   static_cast<float>(snap.playerCellY) + 0.5f);
        const float rOuter = std::clamp(st.zoom * (0.42f + 0.16f * pulse), 4.0f, 10.0f);
        const float rInner = std::clamp(st.zoom * 0.25f, 2.5f, 5.5f);
        dl->AddCircle(pCenter, rOuter, IM_COL32(95, 245, 255, static_cast<int>(140 + 115 * pulse)), 0, 2.0f);
        dl->AddCircleFilled(pCenter, rInner, IM_COL32(255, 255, 255, 255));
    }

    // 5. Compact Legend overlay in bottom-left of canvas
    {
        const ImVec2 legPos(canvasPos.x + 8.0f, canvasMax.y - 24.0f);
        dl->AddRectFilled(ImVec2(legPos.x - 4.0f, legPos.y - 2.0f),
                          ImVec2(canvasPos.x + std::min(canvasSize.x - 8.0f, 415.0f), canvasMax.y - 4.0f),
                          IM_COL32(10, 12, 18, 200), 3.0f);
        float lx = legPos.x;
        const float ly = legPos.y + 7.0f;
        auto legDot = [&](ImU32 col, const char* txt) {
            dl->AddCircleFilled(ImVec2(lx + 4.0f, ly), 4.0f, col);
            dl->AddText(ImVec2(lx + 11.0f, legPos.y), IM_COL32(215, 222, 238, 230), txt);
            lx += ImGui::CalcTextSize(txt).x + 22.0f;
        };
        legDot(IM_COL32(230, 42, 56, 255), "Save");
        legDot(IM_COL32(238, 192, 42, 255), "Warp");
        legDot(IM_COL32(255, 224, 64, 255), "Item");
        legDot(IM_COL32(255, 72, 210, 255), "Miss Soul");
        legDot(IM_COL32(255, 74, 48, 255), "Boss");
        legDot(IM_COL32(255, 195, 45, 255), "Secret");
    }

    dl->PopClipRect();

    // Handle click-to-select room (only if not dragged)
    if (hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Left) && !st.dragMoved && hoveredRoomIndex >= 0) {
        st.selectedRoomIndex = hoveredRoomIndex;
    }

    // Rich hover tooltip
    if (hovered && hoveredRoomIndex >= 0 && hoveredRoomIndex < static_cast<int>(rooms.size())) {
        const auto& rm = rooms[static_cast<size_t>(hoveredRoomIndex)];
        const RoomLiveState live = (snap.valid && hoveredRoomIndex < static_cast<int>(snap.rooms.size()))
                                       ? snap.rooms[static_cast<size_t>(hoveredRoomIndex)]
                                       : RoomLiveState{};
        ImGui::BeginTooltip();
        ImGui::TextColored(AreaBaseColor(rm.areaId), "%s — Room #%u",
                           CastleTracker::GetAreaName(rm.areaId), rm.roomId);
        if (rm.onMainCastleMap) {
            ImGui::Text("Cells: %d / %d visited  |  Pos: (%d, %d)",
                        live.visitedCells, live.totalCells, rm.minX, rm.minY);
        } else {
            ImGui::Text("Chaotic Realm Room  |  Size: %ux%u", rm.widthCells, rm.heightCells);
        }
        if (rm.isSaveRoom) ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "[Save Room]");
        if (rm.isWarpRoom) ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.25f, 1.0f), "[Warp Room]");
        if (rm.isBossRoom) {
            ImGui::TextColored(live.bossDefeated ? ImVec4(0.35f, 0.95f, 0.50f, 1.0f)
                                                 : ImVec4(1.0f, 0.42f, 0.25f, 1.0f),
                               "[Boss: %s — %s]", rm.bossName.c_str(),
                               live.bossDefeated ? "Defeated" : "Alive");
        }
        if (live.hasSecretWallUnbroken) {
            ImGui::TextColored(ImVec4(1.0f, 0.78f, 0.25f, 1.0f), "[Unbroken Secret Wall]");
        }
        if (!rm.enemyIds.empty()) {
            ImGui::Separator();
            ImGui::TextDisabled("Enemies (%zu):", rm.enemyIds.size());
            const auto& bestiary = tracker.GetBestiary();
            const size_t showN = std::min<size_t>(rm.enemyIds.size(), 6u);
            for (size_t i = 0; i < showN; ++i) {
                const uint8_t eid = rm.enemyIds[i];
                const auto& be = bestiary[eid];
                const int sc = snap.valid ? snap.enemySoulCount[eid] : 0;
                if (be.hasSoul) {
                    ImGui::TextColored(sc > 0 ? ImVec4(0.55f, 0.95f, 0.62f, 1.0f)
                                              : ImVec4(1.00f, 0.55f, 0.88f, 1.0f),
                                       "  %s  [%s %d/9]", be.name.c_str(), SoulShortTag(be.soulType), sc);
                } else {
                    ImGui::Text("  %s", be.name.c_str());
                }
            }
            if (rm.enemyIds.size() > showN) {
                ImGui::TextDisabled("  + %zu more...", rm.enemyIds.size() - showN);
            }
        }
        if (!rm.pickupIndices.empty()) {
            ImGui::Separator();
            const auto& allPickups = tracker.GetPickups();
            ImGui::TextDisabled("Pickups (%d uncollected / %d):",
                                live.uncollectedPickups, live.totalApplicablePickups);
            for (size_t pkIdx : rm.pickupIndices) {
                const auto& pk = allPickups[pkIdx];
                const bool got = snap.valid && pkIdx < snap.pickupCollected.size() && snap.pickupCollected[pkIdx] != 0;
                ImGui::TextColored(got ? ImVec4(0.50f, 0.75f, 0.55f, 1.0f)
                                       : ImVec4(1.0f, 0.88f, 0.35f, 1.0f),
                                   "  [%s] %s%s", got ? "x" : " ", pk.name.c_str(),
                                   pk.condition == PickupCondition::HardModeOnly ? " [HARD]"
                                   : (pk.condition == PickupCondition::AllSouls100 ? " [100%]" : ""));
            }
        }
        ImGui::EndTooltip();
    }
}

void DrawRoomInspectorTab(CastleTrackerUiState& st,
                          const CastleTracker& tracker,
                          const CastleProgressSnapshot& snap) {
    const auto& rooms = tracker.GetRooms();
    int rIdx = st.selectedRoomIndex;
    if (rIdx < 0 || rIdx >= static_cast<int>(rooms.size())) {
        rIdx = snap.valid ? snap.currentRoomIndex : 0;
    }
    if (rIdx < 0 || rIdx >= static_cast<int>(rooms.size())) {
        ImGui::TextDisabled("Click any room on the castle map to inspect it.");
        return;
    }

    const auto& rm = rooms[static_cast<size_t>(rIdx)];
    const RoomLiveState live = (snap.valid && rIdx < static_cast<int>(snap.rooms.size()))
                                   ? snap.rooms[static_cast<size_t>(rIdx)]
                                   : RoomLiveState{};

    ImGui::TextColored(AreaBaseColor(rm.areaId), "%s — Room #%u",
                       CastleTracker::GetAreaName(rm.areaId), rm.roomId);
    if (rm.onMainCastleMap) {
        ImGui::Text("Grid: (%d,%d)..(%d,%d)  |  Visited: %d / %d",
                    rm.minX, rm.minY, rm.maxX, rm.maxY, live.visitedCells, live.totalCells);
    } else {
        ImGui::Text("Chaotic Realm  |  Dimensions: %ux%u cells", rm.widthCells, rm.heightCells);
    }

    if (rm.isSaveRoom) { ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "SAVE ROOM"); ImGui::SameLine(); }
    if (rm.isWarpRoom) { ImGui::TextColored(ImVec4(1.0f, 0.84f, 0.25f, 1.0f), "WARP ROOM"); ImGui::SameLine(); }
    if (rm.isBossRoom) {
        ImGui::TextColored(live.bossDefeated ? ImVec4(0.35f, 0.95f, 0.50f, 1.0f)
                                             : ImVec4(1.0f, 0.42f, 0.25f, 1.0f),
                           "BOSS: %s (%s)", rm.bossName.c_str(),
                           live.bossDefeated ? "Defeated" : "Alive");
        ImGui::SameLine();
    }
    if (live.hasSecretWallUnbroken) {
        ImGui::TextColored(ImVec4(1.0f, 0.80f, 0.25f, 1.0f), "SECRET WALL");
        ImGui::SameLine();
    }
    ImGui::NewLine();

    // Optional Practice Warp button (strictly gated on cfg.practice.enablePracticeTools)
    const auto& cfg = aria::config::ConfigSystem::Get().GetConfig();
    if (cfg.practice.enablePracticeTools) {
        if (ImGui::Button("Warp to This Room (Practice)")) {
            PracticeRandomizer::Get().RequestCustomWarp(rm.areaId, rm.roomId, 0, 0, 80, 120, 0);
        }
    } else {
        ImGui::TextDisabled("Enable Practice Tools (F10 > Practice) to warp to rooms.");
    }

    ImGui::Separator();

    // Pickups in room
    ImGui::Text("Static Pickups (%zu):", rm.pickupIndices.size());
    if (rm.pickupIndices.empty()) {
        ImGui::TextDisabled("  None in this room.");
    } else {
        const auto& allPickups = tracker.GetPickups();
        for (size_t pkIdx : rm.pickupIndices) {
            const auto& pk = allPickups[pkIdx];
            const bool got = snap.valid && pkIdx < snap.pickupCollected.size() && snap.pickupCollected[pkIdx] != 0;
            const char* condTag = (pk.condition == PickupCondition::HardModeOnly) ? " [HARD]"
                                  : ((pk.condition == PickupCondition::AllSouls100) ? " [100% SOULS]" : "");
            ImGui::TextColored(got ? ImVec4(0.45f, 0.85f, 0.55f, 1.0f)
                                   : ImVec4(1.00f, 0.86f, 0.32f, 1.0f),
                               "  [%s] %s (%s)%s",
                               got ? "OK" : "--",
                               pk.name.c_str(),
                               CastleTracker::GetPickupCategoryName(pk.category),
                               condTag);
        }
    }

    ImGui::Separator();

    // Enemies in room
    ImGui::Text("Enemies in Room (%zu) — click to highlight all spawns:", rm.enemyIds.size());
    if (rm.enemyIds.empty()) {
        ImGui::TextDisabled("  No enemy spawns in this room.");
    } else {
        const auto& bestiary = tracker.GetBestiary();
        for (uint8_t eid : rm.enemyIds) {
            const auto& be = bestiary[eid];
            const bool def = snap.valid && snap.enemyDefeated[eid] != 0;
            const int sc = snap.valid ? snap.enemySoulCount[eid] : 0;
            const bool d0 = snap.valid && snap.enemyDrop0Obtained[eid] != 0;
            const bool d1 = snap.valid && snap.enemyDrop1Obtained[eid] != 0;

            char rowBuf[192];
            if (be.hasSoul) {
                std::snprintf(rowBuf, sizeof(rowBuf), "[%s] #%03u %s  |  Soul [%s %d/9]##rm_e_%u",
                              def ? "x" : " ", eid, be.name.c_str(), SoulShortTag(be.soulType), sc, eid);
            } else {
                std::snprintf(rowBuf, sizeof(rowBuf), "[%s] #%03u %s  |  No Soul##rm_e_%u",
                              def ? "x" : " ", eid, be.name.c_str(), eid);
            }
            if (ImGui::Selectable(rowBuf, false)) {
                HighlightRoomsAndFocus(st, tracker, be.name + " spawns", be.spawnRoomIndices);
            }
            if (be.dropItem0 != 0 || be.dropItem1 != 0) {
                ImGui::Indent(16.0f);
                ImGui::TextDisabled("Drops: %s%s  |  %s%s",
                                    be.dropItem0 ? be.dropName0.c_str() : "None",
                                    (be.dropItem0 && d0) ? " [OK]" : "",
                                    be.dropItem1 ? be.dropName1.c_str() : "None",
                                    (be.dropItem1 && d1) ? " [OK]" : "");
                ImGui::Unindent(16.0f);
            }
        }
    }
}

void DrawSoulsTab(CastleTrackerUiState& st,
                  const CastleTracker& tracker,
                  const CastleProgressSnapshot& snap) {
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputTextWithHint("##SoulSearch", "Search souls...", st.soulSearch, sizeof(st.soulSearch));
    ImGui::Checkbox("Missing Only##Souls", &st.soulMissingOnly);
    ImGui::SameLine();
    if (ImGui::SmallButton(st.soulTypeFilter == -1 ? "[All]" : "All")) st.soulTypeFilter = -1;
    ImGui::SameLine();
    if (ImGui::SmallButton(st.soulTypeFilter == 0 ? "[Red]" : "Red")) st.soulTypeFilter = 0;
    ImGui::SameLine();
    if (ImGui::SmallButton(st.soulTypeFilter == 1 ? "[Blue]" : "Blue")) st.soulTypeFilter = 1;
    ImGui::SameLine();
    if (ImGui::SmallButton(st.soulTypeFilter == 2 ? "[Yel]" : "Yel")) st.soulTypeFilter = 2;
    ImGui::SameLine();
    if (ImGui::SmallButton(st.soulTypeFilter == 3 ? "[Abil]" : "Abil")) st.soulTypeFilter = 3;

    if (snap.valid) {
        ImGui::TextDisabled("Red %d/%d | Blue %d/%d | Yel %d/%d | Abil %d/%d",
                            snap.redSoulsOwned, kRedSoulCount,
                            snap.blueSoulsOwned, kBlueSoulCount,
                            snap.yellowSoulsOwned, kYellowSoulCount,
                            snap.abilitySoulsOwned, kAbilitySoulCount);
    }
    ImGui::Separator();

    const auto& souls = tracker.GetSouls();
    const auto& bestiary = tracker.GetBestiary();
    ImGui::BeginChild("##SoulsScroll", ImVec2(0.0f, 0.0f), false);
    for (size_t i = 0; i < souls.size(); ++i) {
        const auto& s = souls[i];
        if (st.soulTypeFilter >= 0 && static_cast<int>(s.soulType) != st.soulTypeFilter) continue;
        const int cnt = (snap.valid && i < snap.soulCounts.size()) ? snap.soulCounts[i] : 0;
        if (st.soulMissingOnly && cnt > 0) continue;
        if (!ContainsCaseInsensitive(s.name, st.soulSearch)) continue;

        const char* src = (s.sourceEnemyId >= 0 && s.sourceEnemyId < kBestiaryEnemyCount)
                              ? bestiary[static_cast<size_t>(s.sourceEnemyId)].name.c_str()
                              : "Soul Statue";
        ImGui::PushStyleColor(ImGuiCol_Text, cnt > 0 ? SoulColor(s.soulType) : ImVec4(0.86f, 0.86f, 0.90f, 0.80f));
        char row[192];
        std::snprintf(row, sizeof(row), "[%s %d/9] %s  (%s, %zu rm)##soul_%zu",
                      SoulShortTag(s.soulType), cnt, s.name.c_str(), src, s.roomIndices.size(), i);
        if (ImGui::Selectable(row, false)) {
            HighlightRoomsAndFocus(st, tracker, s.name + " soul", s.roomIndices);
        }
        ImGui::PopStyleColor();
    }
    ImGui::EndChild();
}

void DrawBestiaryTab(CastleTrackerUiState& st,
                     const CastleTracker& tracker,
                     const CastleProgressSnapshot& snap) {
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputTextWithHint("##BestiarySearch", "Search enemies or drops...", st.bestiarySearch, sizeof(st.bestiarySearch));
    static constexpr const char* kFilters[] = {"All (113)", "Undefeated", "Missing Soul", "Missing Drops", "Bosses Only"};
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::Combo("##BestiaryFilter", &st.bestiaryFilter, kFilters, 5);
    ImGui::Separator();

    const auto& bestiary = tracker.GetBestiary();
    ImGui::BeginChild("##BestiaryScroll", ImVec2(0.0f, 0.0f), false);
    for (int e = 0; e < kBestiaryEnemyCount; ++e) {
        const auto& be = bestiary[static_cast<size_t>(e)];
        const bool def = snap.valid && snap.enemyDefeated[static_cast<size_t>(e)] != 0;
        const int sc = snap.valid ? snap.enemySoulCount[static_cast<size_t>(e)] : 0;
        const bool d0 = snap.valid && snap.enemyDrop0Obtained[static_cast<size_t>(e)] != 0;
        const bool d1 = snap.valid && snap.enemyDrop1Obtained[static_cast<size_t>(e)] != 0;

        if (st.bestiaryFilter == 1 && def) continue;
        if (st.bestiaryFilter == 2 && (!be.hasSoul || sc > 0)) continue;
        if (st.bestiaryFilter == 3) {
            const bool missingAnyDrop = (be.dropItem0 != 0 && !d0) || (be.dropItem1 != 0 && !d1);
            if (!missingAnyDrop) continue;
        }
        if (st.bestiaryFilter == 4 && !be.isBoss) continue;

        const bool matchesText = ContainsCaseInsensitive(be.name, st.bestiarySearch) ||
                                 ContainsCaseInsensitive(be.dropName0, st.bestiarySearch) ||
                                 ContainsCaseInsensitive(be.dropName1, st.bestiarySearch);
        if (!matchesText) continue;

        char row[220];
        if (be.hasSoul) {
            std::snprintf(row, sizeof(row), "[%s] #%03d %s  |  HP %u  [%s %d/9] (%zu rm)##be_%d",
                          def ? "x" : " ", e, be.name.c_str(), be.hp, SoulShortTag(be.soulType), sc,
                          be.spawnRoomIndices.size(), e);
        } else {
            std::snprintf(row, sizeof(row), "[%s] #%03d %s  |  HP %u  [No Soul] (%zu rm)##be_%d",
                          def ? "x" : " ", e, be.name.c_str(), be.hp, be.spawnRoomIndices.size(), e);
        }
        if (ImGui::Selectable(row, false)) {
            HighlightRoomsAndFocus(st, tracker, be.name + " spawns", be.spawnRoomIndices);
        }
        if (ImGui::IsItemHovered()) {
            ImGui::BeginTooltip();
            ImGui::Text("#%03d %s%s", e, be.name.c_str(), be.isBoss ? " [BOSS]" : "");
            ImGui::Text("HP: %u  |  ATK: %u  |  DEF: %u  |  EXP: %u", be.hp, be.attack, be.defense, be.exp);
            ImGui::Text("Weak: %s  |  Resist: %s",
                        CastleTracker::FormatElementMask(be.weaknessMask).c_str(),
                        CastleTracker::FormatElementMask(be.resistMask).c_str());
            if (be.hasSoul) {
                ImGui::TextColored(SoulColor(be.soulType), "Soul: %s (%s, Owned: %d/9)",
                                   be.soulName.c_str(), CastleTracker::GetSoulTypeName(be.soulType), sc);
            }
            if (be.dropItem0 != 0) {
                ImGui::Text("Drop 1: %s [%s]", be.dropName0.c_str(), d0 ? "Obtained" : "Unobtained");
            }
            if (be.dropItem1 != 0) {
                ImGui::Text("Drop 2: %s [%s]", be.dropName1.c_str(), d1 ? "Obtained" : "Unobtained");
            }
            ImGui::TextDisabled("Click to highlight all %zu spawn room(s) on map.", be.spawnRoomIndices.size());
            ImGui::EndTooltip();
        }
    }
    ImGui::EndChild();
}

void DrawPickupsTab(CastleTrackerUiState& st,
                    const CastleTracker& tracker,
                    const CastleProgressSnapshot& snap) {
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputTextWithHint("##PickupSearch", "Search items, weapons, armor...", st.pickupSearch, sizeof(st.pickupSearch));
    static constexpr const char* kPkFilters[] = {
        "All Pickups (121)", "Missing Only", "Normal Mode", "Hard Mode Only", "Soul Statues"
    };
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::Combo("##PickupFilter", &st.pickupFilter, kPkFilters, 5);
    ImGui::Separator();

    const auto& pickups = tracker.GetPickups();
    ImGui::BeginChild("##PickupsScroll", ImVec2(0.0f, 0.0f), false);
    for (size_t i = 0; i < pickups.size(); ++i) {
        const auto& pk = pickups[i];
        const bool got = snap.valid && i < snap.pickupCollected.size() && snap.pickupCollected[i] != 0;
        if (st.pickupFilter == 1) {
            if (got) continue;
            if (pk.condition == PickupCondition::HardModeOnly && snap.valid && !snap.isHardMode) continue;
        } else if (st.pickupFilter == 2 && pk.condition != PickupCondition::Normal) {
            continue;
        } else if (st.pickupFilter == 3 && pk.condition != PickupCondition::HardModeOnly) {
            continue;
        } else if (st.pickupFilter == 4 &&
                   pk.category != PickupCategory::RedSoul &&
                   pk.category != PickupCategory::BlueSoul &&
                   pk.category != PickupCategory::YellowSoul &&
                   pk.category != PickupCategory::AbilitySoul) {
            continue;
        }
        if (!ContainsCaseInsensitive(pk.name, st.pickupSearch) &&
            !ContainsCaseInsensitive(CastleTracker::GetAreaName(pk.areaId), st.pickupSearch)) {
            continue;
        }

        const char* cond = (pk.condition == PickupCondition::HardModeOnly) ? " [HARD]"
                           : ((pk.condition == PickupCondition::AllSouls100) ? " [100%]" : "");
        ImGui::PushStyleColor(ImGuiCol_Text, got ? ImVec4(0.45f, 0.85f, 0.55f, 0.85f)
                                                 : ImVec4(1.00f, 0.88f, 0.42f, 1.0f));
        char row[220];
        std::snprintf(row, sizeof(row), "[%s] %s%s  —  %s #%u##pk_%zu",
                      got ? "OK" : "--", pk.name.c_str(), cond,
                      CastleTracker::GetAreaName(pk.areaId), pk.roomId, i);
        if (ImGui::Selectable(row, false)) {
            HighlightRoomsAndFocus(st, tracker, pk.name, {pk.roomIndex});
        }
        ImGui::PopStyleColor();
    }
    ImGui::EndChild();
}

void DrawAreasAndBossesTab(CastleTrackerUiState& st,
                           const CastleTracker& tracker,
                           const CastleProgressSnapshot& snap) {
    ImGui::BeginChild("##AreasBossesScroll", ImVec2(0.0f, 0.0f), false);

    ImGui::Text("Boss Checklist (%d / %d):", snap.bossesDefeated, snap.bossesTotal);
    const auto& bosses = tracker.GetBosses();
    for (size_t i = 0; i < bosses.size(); ++i) {
        const auto& b = bosses[i];
        const bool def = snap.valid &&
                         ((b.flagMask != 0u) ? ((snap.bossEventFlags & b.flagMask) != 0u)
                                             : (b.enemyId < kBestiaryEnemyCount && snap.enemyDefeated[b.enemyId] != 0u));
        ImGui::PushStyleColor(ImGuiCol_Text, def ? ImVec4(0.42f, 0.92f, 0.55f, 1.0f)
                                                 : ImVec4(1.00f, 0.52f, 0.36f, 1.0f));
        char row[160];
        std::snprintf(row, sizeof(row), "[%s] %s  —  %s##boss_%zu",
                      def ? "DEFEATED" : " ALIVE  ", b.name, CastleTracker::GetAreaName(b.areaId), i);
        if (ImGui::Selectable(row, false) && b.roomIndex >= 0) {
            HighlightRoomsAndFocus(st, tracker, std::string("Boss: ") + b.name, {b.roomIndex});
        }
        ImGui::PopStyleColor();
    }

    ImGui::Separator();
    ImGui::Text("Castle Areas (click to highlight):");
    const auto& rooms = tracker.GetRooms();
    for (int a = 0; a < kCastleAreaCount; ++a) {
        const auto& ap = snap.areas[static_cast<size_t>(a)];
        const float pct = (ap.totalCells > 0) ? (100.0f * static_cast<float>(ap.visitedCells) / static_cast<float>(ap.totalCells)) : 0.0f;
        ImGui::PushStyleColor(ImGuiCol_Text, AreaBaseColor(static_cast<uint8_t>(a)));
        char row[192];
        if (ap.totalCells > 0) {
            std::snprintf(row, sizeof(row), "%s  |  %d/%d (%.1f%%)  |  Items %d/%d##area_%d",
                          ap.name, ap.visitedCells, ap.totalCells, pct,
                          ap.collectedPickups, ap.totalPickups, a);
        } else {
            std::snprintf(row, sizeof(row), "%s  |  %d rooms  |  Items %d/%d##area_%d",
                          ap.name, ap.totalRooms, ap.collectedPickups, ap.totalPickups, a);
        }
        if (ImGui::Selectable(row, false)) {
            std::vector<int> areaRooms;
            for (const auto& rm : rooms) {
                if (rm.areaId == static_cast<uint8_t>(a)) areaRooms.push_back(rm.index);
            }
            if (a == 11) st.showChaoticRealm = true;
            HighlightRoomsAndFocus(st, tracker, std::string("Area: ") + ap.name, areaRooms);
        }
        ImGui::PopStyleColor();
    }

    ImGui::EndChild();
}

} // namespace

void RenderCastleTrackerPanel(const uint8_t* ewram, size_t ewramSize, bool embeddedInOverlay) {
    auto& tracker = CastleTracker::Get();
    auto& cfg = aria::config::ConfigSystem::Get().GetConfig();
    auto& gcfg = cfg.gameplay;
    auto& st = UiState();

    if (!tracker.IsIndexed()) {
        ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.35f, 1.0f),
                           "Castle Atlas not yet indexed (waiting for validated USA ROM).");
        return;
    }

    // Refresh live EWRAM snapshot every 4 UI frames (or on first open)
    if (ewram && ewramSize >= 0x20000 && (!st.snapshot.valid || (st.evalCounter % 4u) == 0u)) {
        tracker.EvaluateLiveState(ewram, ewramSize, st.snapshot);
        if (st.selectedRoomIndex < 0 && st.snapshot.currentRoomIndex >= 0) {
            st.selectedRoomIndex = st.snapshot.currentRoomIndex;
        }
        if (st.snapshot.currentArea == 11) {
            st.showChaoticRealm = true;
        }
    }
    ++st.evalCounter;

    const auto& snap = st.snapshot;
    bool configChanged = false;

    // -------------------------------------------------------------------------
    // Top Completionist Progress Header
    // -------------------------------------------------------------------------
    {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%.1f%% (%d/%d)",
                      static_cast<float>(snap.mapCompletionTenths) * 0.1f,
                      snap.visitedCells, kCastleTotalCells);
        DrawCompletionPill("Map", buf, static_cast<float>(snap.visitedCells) / static_cast<float>(kCastleTotalCells),
                           ImVec4(0.42f, 0.78f, 1.00f, 1.0f));

        ImGui::SameLine(0.0f, 12.0f);
        std::snprintf(buf, sizeof(buf), "%.1f%% (%d/%d +%dA)",
                      static_cast<float>(snap.soulCompletionTenths) * 0.1f,
                      snap.collectibleSoulsOwned, kCollectibleSoulTotal, snap.abilitySoulsOwned);
        DrawCompletionPill("Souls", buf, static_cast<float>(snap.collectibleSoulsOwned) / static_cast<float>(kCollectibleSoulTotal),
                           ImVec4(1.00f, 0.45f, 0.85f, 1.0f));

        ImGui::SameLine(0.0f, 12.0f);
        std::snprintf(buf, sizeof(buf), "%d/%d", snap.bestiaryDefeated, kBestiaryEnemyCount);
        DrawCompletionPill("Bestiary", buf, static_cast<float>(snap.bestiaryDefeated) / static_cast<float>(kBestiaryEnemyCount),
                           ImVec4(1.00f, 0.62f, 0.34f, 1.0f));

        ImGui::SameLine(0.0f, 12.0f);
        const int pkDenom = std::max(1, snap.pickupsApplicable);
        std::snprintf(buf, sizeof(buf), "%d/%d", snap.pickupsCollected, snap.pickupsApplicable);
        DrawCompletionPill("Items", buf, static_cast<float>(snap.pickupsCollected) / static_cast<float>(pkDenom),
                           ImVec4(1.00f, 0.86f, 0.32f, 1.0f));

        ImGui::SameLine(0.0f, 12.0f);
        const int bDenom = std::max(1, snap.bossesTotal);
        std::snprintf(buf, sizeof(buf), "%d/%d", snap.bossesDefeated, snap.bossesTotal);
        DrawCompletionPill("Bosses", buf, static_cast<float>(snap.bossesDefeated) / static_cast<float>(bDenom),
                           ImVec4(0.44f, 0.94f, 0.56f, 1.0f));
    }

    ImGui::Separator();

    // -------------------------------------------------------------------------
    // Synchronized Map Options & Filter Toolbar
    // -------------------------------------------------------------------------
    if (embeddedInOverlay) {
        if (ImGui::Checkbox("Pop-out Window [N]", &gcfg.showInteractiveCastleMap)) configChanged = true;
        ImGui::SameLine();
    }
    if (ImGui::Checkbox("Unvisited", &gcfg.castleMapShowUnvisited)) configChanged = true;
    ImGui::SameLine();
    if (ImGui::Checkbox("Pickups", &gcfg.castleMapShowPickups)) configChanged = true;
    ImGui::SameLine();
    if (ImGui::Checkbox("Miss Souls", &gcfg.castleMapShowMissingSouls)) configChanged = true;
    ImGui::SameLine();
    if (ImGui::Checkbox("Bosses", &gcfg.castleMapShowBosses)) configChanged = true;
    ImGui::SameLine();
    if (ImGui::Checkbox("Secrets", &gcfg.castleMapShowSecretWalls)) configChanged = true;
    ImGui::SameLine();
    ImGui::Checkbox("Chaotic Realm", &st.showChaoticRealm);

    // Filter mode buttons + Camera controls
    static constexpr const char* kFilterLabels[] = {
        "All", "Missing Cells", "Missing Souls", "Uncollected Items", "Bosses", "Save/Warp"
    };
    for (int f = 0; f < 6; ++f) {
        if (f > 0) ImGui::SameLine(0.0f, 4.0f);
        const bool active = (static_cast<int>(st.filterMode) == f);
        if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.28f, 0.52f, 0.86f, 0.95f));
        if (ImGui::SmallButton(kFilterLabels[f])) {
            st.filterMode = static_cast<MapFilterMode>(f);
        }
        if (active) ImGui::PopStyleColor();
    }
    ImGui::SameLine(0.0f, 10.0f);
    if (ImGui::SmallButton("Center Player") && snap.valid) {
        CenterCameraOnCell(st, static_cast<float>(snap.playerCellX) + 0.5f,
                           static_cast<float>(snap.playerCellY) + 0.5f);
        if (snap.currentRoomIndex >= 0) st.selectedRoomIndex = snap.currentRoomIndex;
    }
    ImGui::SameLine(0.0f, 4.0f);
    if (ImGui::SmallButton("Reset View")) {
        st.cameraInitialized = false;
    }

    if (!st.highlightedRooms.empty()) {
        ImGui::SameLine(0.0f, 10.0f);
        ImGui::TextColored(ImVec4(1.0f, 0.82f, 0.25f, 1.0f), "Highlight: %s (%zu rm)",
                           st.highlightLabel.c_str(), st.highlightedRooms.size());
        ImGui::SameLine(0.0f, 6.0f);
        if (ImGui::SmallButton("Clear##ClearHL")) {
            st.highlightedRooms.clear();
            st.highlightLabel.clear();
        }
    }

    if (configChanged) {
        SaveAndPushConfig();
    }

    // -------------------------------------------------------------------------
    // Main Two-Column Split: Map Canvas (Left) + Tabbed Inspector (Right)
    // -------------------------------------------------------------------------
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float minInspectorW = embeddedInOverlay ? 220.0f : 310.0f;
    const float mapWidth = std::max(240.0f, avail.x - std::max(minInspectorW, avail.x * 0.36f) - 8.0f);
    const float panelHeight = std::max(220.0f, avail.y - 2.0f);

    ImGui::BeginChild("##CastleMapPane", ImVec2(mapWidth, panelHeight), false,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    DrawInteractiveMapCanvas(st, tracker, snap, gcfg, mapWidth, panelHeight);
    ImGui::EndChild();

    ImGui::SameLine(0.0f, 8.0f);

    ImGui::BeginChild("##CastleInspectorPane", ImVec2(0.0f, panelHeight), true);
    if (ImGui::BeginTabBar("##CastleInspectorTabs")) {
        if (ImGui::BeginTabItem("Room")) {
            DrawRoomInspectorTab(st, tracker, snap);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Souls")) {
            DrawSoulsTab(st, tracker, snap);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Bestiary")) {
            DrawBestiaryTab(st, tracker, snap);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Items")) {
            DrawPickupsTab(st, tracker, snap);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Areas/Boss")) {
            DrawAreasAndBossesTab(st, tracker, snap);
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::EndChild();
}

void RenderCastleTrackerWindow(const uint8_t* ewram, size_t ewramSize) {
    auto& cfg = aria::config::ConfigSystem::Get().GetConfig();
    if (!cfg.gameplay.showInteractiveCastleMap) return;

    const float uiScale = aria::platform::AccessibilityAndDeck::Get().GetUiScale();
    const float textScale = aria::platform::AccessibilityAndDeck::Get().GetTextScale();
    const bool highContrast = cfg.accessibility.highContrastMode;

    ImGui::SetNextWindowSize(ImVec2(980.0f * uiScale, 620.0f * uiScale), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowBgAlpha(highContrast ? 0.98f : 0.95f);
    if (highContrast) {
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(1.0f, 0.95f, 0.25f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.03f, 0.03f, 0.05f, 0.98f));
    }

    bool open = cfg.gameplay.showInteractiveCastleMap;
    if (ImGui::Begin("Interactive Castle Completionist Map & Bestiary [N / Shift+M]", &open)) {
        ImGui::SetWindowFontScale(textScale);
        RenderCastleTrackerPanel(ewram, ewramSize, false);
    }
    ImGui::End();

    if (highContrast) ImGui::PopStyleColor(2);

    if (!open) {
        cfg.gameplay.showInteractiveCastleMap = false;
        SaveAndPushConfig();
    }
}

} // namespace aria::ui
