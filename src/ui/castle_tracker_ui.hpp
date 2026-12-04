#pragma once

#include <cstddef>
#include <cstdint>

namespace aria::ui {

// Renders the shared Interactive Castle Completionist Map & Bestiary/Soul Tracker
// panel (used both by the standalone [N / Shift+M] window and F10 Overlay Tab 12).
void RenderCastleTrackerPanel(const uint8_t* ewram, size_t ewramSize, bool embeddedInOverlay);

// Renders the standalone resizable Interactive Castle Map window when
// cfg.gameplay.showInteractiveCastleMap is enabled. Zero work when disabled.
void RenderCastleTrackerWindow(const uint8_t* ewram, size_t ewramSize);

} // namespace aria::ui
