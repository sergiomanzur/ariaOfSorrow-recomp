#pragma once

#include <cstddef>
#include <cstdint>

namespace aria::ui {

// Renders the interactive tabbed In-Game Feature & Modernization Overlay Menu
// (toggled via F10 or Esc -> Developer -> Quick Feature Overlay Menu).
// Every new feature has an on/off toggle here synchronized with ConfigSystem
// and the Esc Settings Menu.
void RenderFeatureOverlayMenu(const uint8_t* ewram, size_t ewramSize);

} // namespace aria::ui
