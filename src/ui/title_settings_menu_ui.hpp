#pragma once

namespace aria::ui {

// Renders the "SETTINGS" third option on Aria of Sorrow's Title Screen below
// "SOUL TRADE" in pixel-matched GBA typography and handles direct tap/click.
void RenderTitleSettingsMenuOverlay(float vpX, float vpY, float vpW, float vpH,
                                    int baseW, int baseH, bool runtimeUiOpen);

} // namespace aria::ui
