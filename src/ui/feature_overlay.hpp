#pragma once

#include <cstddef>
#include <cstdint>

namespace aria::ui {

// Renders the interactive tabbed In-Game Feature & Modernization Overlay Menu
// (toggled via F10 or Esc -> Developer -> Quick Feature Overlay Menu).
// Every new feature has an on/off toggle here synchronized with ConfigSystem
// and the Esc Settings Menu.
void RenderFeatureOverlayMenu(const uint8_t* ewram, size_t ewramSize);

// Renders animated achievement unlock toast banners (when achievements & toasts are enabled).
void RenderAchievementToastHud();

// Renders the compact live Performance Profiler HUD [F11] (FPS, 1% low, frame-time graph).
void RenderPerfProfilerHud();

} // namespace aria::ui
