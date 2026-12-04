#pragma once

#include <cstddef>
#include <cstdint>

#if defined(GBARECOMP_RUNTIME_UI)
namespace aria::ui {

// Renders the shared Visual Save-State Browser card grid (used both inside the
// F10 Quick Feature Overlay's "Save States" tab and in the standalone F12 window).
void RenderSaveStateBrowserContents(const uint8_t* ewram, size_t ewramSize, bool& outConfigChanged);

// Renders the standalone Visual Save-State Browser window [F12] when enabled.
void RenderStandaloneSaveStateBrowserWindow(const uint8_t* ewram, size_t ewramSize);

// Releases cached GPU SDL_Texture thumbnails cleanly before shutdown.
void ShutdownSaveStateBrowserUi();

} // namespace aria::ui
#endif
