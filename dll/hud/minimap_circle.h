#pragma once

#include "config/settings.h"

#include <cstdint>

namespace glmod {

struct MinimapTrackUvBounds {
    float uMin = 0.0f;
    float uMax = 1.0f;
    float vMin = 0.0f;
    float vMax = 1.0f;
    bool  valid = false;
};

// Applies the requested minimap texture shape (Default vanilla, Circle Expanded, or Square
// used by Square / Full View) to minimap_mask.tga and minimap.tga in GPU memory.
// Captures the exact vanilla BC7 bytes on first overwrite so switching back to Default
// restores pixel-exact vanilla textures, and is a zero-cost no-op when already on Default.
bool EnsureMinimapTextureStyle(uintptr_t exeBase, void* minimapElem, HudMinimapType type);

// Performs a one-shot GPU readback of HudMinimapControl's miniMapTexture render target to find
// the tight UV bounding box of drawn track pixels (removing Codemasters' baked border padding).
bool QueryMinimapTrackTightUvBounds(uintptr_t exeBase,
                                    void* minimapMaskElem,
                                    void* cachedCmuiTex,
                                    MinimapTrackUvBounds* outBounds);

} // namespace glmod
