#pragma once

struct ImDrawList;

namespace aria::graphics {

// ImGui foreground renderer for CombatOverlay snapshots (floating enemy HP
// bars, elemental weak/resist chips, and frame-exact hitboxes/hurtboxes).
void RenderCombatOverlayImGui(ImDrawList* drawList,
                              float vpX, float vpY, float vpW, float vpH,
                              int baseW, int baseH,
                              bool showEnemyHpBars,
                              bool showEnemyWeaknesses,
                              bool showHitboxes);

} // namespace aria::graphics
