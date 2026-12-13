#include "hud/hud_layout_preview.h"
#include "hud/hud_element_align.h"
#include "hud/minimap_circle.h"
#include "core/logger.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace glmod {
namespace {

// Verified RVAs in GridLegends.exe (base 0x140000000)
constexpr uintptr_t kRvaGetRootElement         = 0x00293B90;
constexpr uintptr_t kRvaSetEngineString        = 0x00371F40;
constexpr uintptr_t kRvaDestroyTemplateBuilder = 0x008C1850;
constexpr uintptr_t kRvaAttachChildElement     = 0x008C9800;
constexpr uintptr_t kRvaFindChildById          = 0x008CE900;
constexpr uintptr_t kRvaBuildTemplate          = 0x008D3610;
constexpr uintptr_t kRvaMarkTransformDirty     = 0x008D4530;
constexpr uintptr_t kRvaUiSetHeight            = 0x008DF460;
constexpr uintptr_t kRvaUiSetMargin            = 0x008DFB60;
constexpr uintptr_t kRvaUiSetOpacity           = 0x008DFE30;
constexpr uintptr_t kRvaUiSetRotationZ         = 0x008E2800;
constexpr uintptr_t kRvaUiSetVisible           = 0x008E3090;
constexpr uintptr_t kRvaUiSetWidth             = 0x008E33D0;
constexpr uintptr_t kRvaInitTemplateBuilder    = 0x008EEFA0;
constexpr uintptr_t kRvaInitTemplateRef        = 0x008EF1B0;
constexpr uintptr_t kRvaGetUiAllocator         = 0x008F8250;
constexpr uintptr_t kRvaElemLock               = 0x00906640;
constexpr uintptr_t kRvaElemUnlock             = 0x00906950;
constexpr uintptr_t kRvaRectElementVTable      = 0x015570F8;

constexpr uintptr_t kOffElemParent             = 0x028;
constexpr uintptr_t kOffElemChildrenBegin      = 0x038;
constexpr uintptr_t kOffElemChildrenEnd        = 0x040;
constexpr uintptr_t kOffElemWidth              = 0x120;
constexpr uintptr_t kOffElemHeight             = 0x124;
constexpr uintptr_t kOffElemHAlign             = 0x128;
constexpr uintptr_t kOffElemVAlign             = 0x129;
constexpr uintptr_t kOffElemMarginTop          = 0x12C;
constexpr uintptr_t kOffElemMarginBottom       = 0x130;
constexpr uintptr_t kOffElemMarginLeft         = 0x134;
constexpr uintptr_t kOffElemMarginRight        = 0x138;
constexpr uintptr_t kOffElemIgnoreParentTf     = 0x158;
constexpr uintptr_t kOffElemScaleX             = 0x170;
constexpr uintptr_t kOffElemScaleY             = 0x174;
constexpr uintptr_t kOffElemPivotX             = 0x180;
constexpr uintptr_t kOffElemPivotY             = 0x184;
constexpr uintptr_t kOffElemTransformFlag      = 0x240;
constexpr uintptr_t kOffElemMutex              = 0x2A0;
constexpr uintptr_t kOffElemLayoutRect         = 0x2D8;
constexpr uintptr_t kOffElemVisualDirty        = 0x300;
constexpr uintptr_t kOffElemChildVisualDirty   = 0x301;
constexpr uintptr_t kOffElemLayoutDirty        = 0x304;
constexpr uintptr_t kOffElemChildLayoutDirty   = 0x305;
constexpr uintptr_t kOffElemSelfTfDirty        = 0x306;
constexpr uintptr_t kOffElemChildTfDirty       = 0x307;
constexpr uintptr_t kOffRectColour             = 0x310;

constexpr int8_t kMarginTop  = 0;
constexpr int8_t kMarginLeft = 2;

// Panel preview placement inside smart_panel (x=1243..1803, y=210..894; below options_info_panel)
constexpr float kPanelX        = 1243.0f;
constexpr float kPanelY        = 388.0f;
constexpr float kPanelMaxW     = 560.0f;
constexpr float kPanelMaxH     = 336.0f;
constexpr float kUiRefWidth    = 1920.0f;
constexpr float kUiRefHeight   = 1080.0f;
constexpr float kUiPxPerUnit   = 10.8f;

constexpr uint32_t MakeRGBA(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    return (static_cast<uint32_t>(a) << 24) |
           (static_cast<uint32_t>(b) << 16) |
           (static_cast<uint32_t>(g) << 8)  |
           static_cast<uint32_t>(r);
}

// Palette matching native GRID Legends dark translucent UI + GRID blue accent
constexpr uint32_t kColPanelBg          = MakeRGBA(10,  14,  20, 224);
constexpr uint32_t kColPanelBorder      = MakeRGBA(255, 255, 255,  72);
constexpr uint32_t kColCrosshair        = MakeRGBA(255, 255, 255,  26);
constexpr uint32_t kColSafeGuide        = MakeRGBA(255, 255, 255,  42);
constexpr uint32_t kColSafeZoneBorder   = MakeRGBA(88,  208, 255, 165);

constexpr uint32_t kColAnchorIdle       = MakeRGBA(185, 200, 218, 125);
constexpr uint32_t kColAnchorActive     = MakeRGBA(24,  134, 232, 255);
constexpr uint32_t kColTether           = MakeRGBA(24,  134, 232, 195);

constexpr uint32_t kColCardIdleFill     = MakeRGBA(32,  42,  56, 135);
constexpr uint32_t kColCardIdleBorder   = MakeRGBA(210, 224, 240, 125);
constexpr uint32_t kColCardSelFill      = MakeRGBA(24,  134, 232,  82);
constexpr uint32_t kColCardSelBorder    = MakeRGBA(24,  134, 232, 255);
constexpr uint32_t kColCardOverlapFill  = MakeRGBA(232, 62,  52,  76);
constexpr uint32_t kColCardOverlapBdr   = MakeRGBA(240, 74,  62, 245);
constexpr uint32_t kColGhostBorder      = MakeRGBA(248, 186, 48, 165);

constexpr uint32_t kColFsIdleFill       = MakeRGBA(20,  28,  40,  72);
constexpr uint32_t kColFsIdleBorder     = MakeRGBA(215, 228, 242, 105);
constexpr uint32_t kColFsSelFill        = MakeRGBA(24,  134, 232,  58);
constexpr uint32_t kColFsSelBorder      = MakeRGBA(24,  134, 232, 240);

constexpr uint32_t kColRealSelFill      = MakeRGBA(24,  134, 232,  34);
constexpr uint32_t kColRealOverlapFill  = MakeRGBA(232, 62,  52,   42);
constexpr uint32_t kColTeammateIcon     = MakeRGBA(72,  224, 118, 255);
constexpr uint32_t kColNemesisIcon      = MakeRGBA(240, 68,  60,  255);
constexpr uint32_t kColMinimapTrack     = MakeRGBA(230, 236, 245, 225);
constexpr uint32_t kColMinimapStart     = MakeRGBA(92,  228, 108, 255);
constexpr uint32_t kColMinimapRival     = MakeRGBA(215, 222, 232, 235);

using FnGetRootElement       = void**(*)(void* obj, void** outPtr);
using FnInitTemplateRef      = void(*)(uint64_t* outHash, const char* templateId);
using FnInitTemplateBuilder  = void(*)(void* builder, const uint64_t* tplHash);
using FnSetEngineString      = void(*)(void* engStr, const char* cstr);
using FnBuildTemplate        = void**(*)(void* builder, void** outUnique);
using FnDestroyTemplateBldr  = void(*)(void* builder);
using FnAttachChildElement   = void*(*)(void* parentElem, void** pUnique);
using FnFindChildById        = void*(*)(void* parentElem, const char* id);
using FnUiSetBool            = void(*)(void* elem, uint8_t val);
using FnUiSetFloat           = void(*)(void* elem, float val);
using FnUiSetMargin          = void(*)(void* elem, int8_t side, float val);
using FnGetUiAllocator       = void*(*)();
using FnTextElemSetText      = void(*)(void* textElem, const char* text);
using FnElemMutexOp          = void(*)(void* mutexField);
using FnMarkDirty            = void(*)(void* elem);

struct RectHandle {
    void* wrapper = nullptr;
    void* rect = nullptr;
};

struct TextHandle {
    void* wrapper = nullptr;
    void* text = nullptr;
};

struct BoxVisual {
    RectHandle fill{};
    RectHandle borderTop{};
    RectHandle borderBot{};
    RectHandle borderLeft{};
    RectHandle borderRight{};
    TextHandle label{};
};

struct RealHudLayer {
    void* container = nullptr; // Empty NullElement (1920x1080) placed beneath highlight boxes
    bool built = false;
    void* elems[HUD_ELEM_COUNT]{};
    void* proxMarkers[3]{};
    HudPerElemAlignState perElemAlign[HUD_ELEM_COUNT]{};
    uint8_t lastRpDockH = 0xFFu;
    HudDriverIconMode lastRpIconMode = HUD_DRIVER_ICON_DEFAULT;
    // Live preview handles for minimap radius & icon scaling
    RectHandle minimapTrackSegs[12]{};
    RectHandle minimapSf{};
    RectHandle minimapDots[4]{};
    void* speedoRpmDial = nullptr;
    void* speedoDlc3Bg = nullptr;
    void* minimapBg = nullptr;
    void* minimapDlc3Bg = nullptr;
    void* minimapArrow = nullptr;
    float lastMinimapRadiusPct = -1.0f;
    float lastMinimapIconScale = -1.0f;
    HudMinimapType lastMinimapType = HUD_MINIMAP_TYPE_COUNT;
    bool lastMinimapAutoRotate = true;
    float lastMinimapBgOpacityPct = -1.0f;
    bool lastSpeedoDlc3 = false;
    bool lastSpeedoBoost = false;
    bool lastMinimapDlc3 = false;
    bool minimapStyleApplied = false;
    int minimapStyleAttempts = 0;
};

struct PreviewCanvas {
    bool built = false;
    RectHandle bg{};
    RectHandle borderTop{};
    RectHandle borderBot{};
    RectHandle borderLeft{};
    RectHandle borderRight{};
    RectHandle crossH{};
    RectHandle crossV{};
    RectHandle safeLeft{};
    RectHandle safeRight{};
    BoxVisual safeZoneBox{};
    RealHudLayer realHud{};
    RectHandle anchorDots[HUD_ANCHOR_COUNT]{};
    RectHandle tether{};
    BoxVisual ghost{};
    RectHandle proxArcSegs[8]{};
    RectHandle proxSideDots[2]{};
    BoxVisual cards[HUD_ELEM_COUNT]{};
};

struct FullscreenOverlay {
    bool built = false;
    BoxVisual safeZoneBox{};
    RealHudLayer realHud{};
    RectHandle anchorDot{};
    RectHandle tether{};
    BoxVisual ghost{};
    RectHandle proxArcSegs[8]{};
    RectHandle proxSideDots[2]{};
    BoxVisual cards[HUD_ELEM_COUNT]{};
};

struct PreviewState {
    void* currentScreen = nullptr;
    void* screenRoot = nullptr;
    PreviewCanvas panel{};
    FullscreenOverlay fs{};
    bool visible = false;
    uint32_t idCounter = 0;
    int measuredSyncFrames = 0;

    void Clear() {
        currentScreen = nullptr;
        screenRoot = nullptr;
        panel = {};
        fs = {};
        visible = false;
        idCounter = 0;
        measuredSyncFrames = 0;
    }
};

uintptr_t g_exeBase = 0;
PreviewState g_pv;

// ---- SEH helpers ----

bool SafeReadPtr(uintptr_t addr, void** outVal) {
    if (addr < 0x10000 || !outVal) return false;
    __try {
        *outVal = *reinterpret_cast<void* const*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadRect(void* elem, float outXYWH[4]) {
    if (!elem || !outXYWH) return false;
    __try {
        const float* r = reinterpret_cast<const float*>(reinterpret_cast<uintptr_t>(elem) + kOffElemLayoutRect);
        outXYWH[0] = r[0];
        outXYWH[1] = r[1];
        outXYWH[2] = r[2];
        outXYWH[3] = r[3];
        return std::isfinite(r[0]) && std::isfinite(r[1]) && std::isfinite(r[2]) && std::isfinite(r[3]);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeWriteUInt8(uintptr_t addr, uint8_t val) {
    if (addr < 0x10000) return false;
    __try {
        *reinterpret_cast<uint8_t*>(addr) = val;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeWriteUInt32(uintptr_t addr, uint32_t val) {
    if (addr < 0x10000) return false;
    __try {
        *reinterpret_cast<uint32_t*>(addr) = val;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeWriteScaleAndPivot(void* elem, float sx, float sy, float px, float py) {
    if (!elem) return false;
    __try {
        uintptr_t b = reinterpret_cast<uintptr_t>(elem);
        *reinterpret_cast<float*>(b + kOffElemScaleX) = sx;
        *reinterpret_cast<float*>(b + kOffElemScaleY) = sy;
        *reinterpret_cast<float*>(b + kOffElemPivotX) = px;
        *reinterpret_cast<float*>(b + kOffElemPivotY) = py;
        *reinterpret_cast<uint8_t*>(b + kOffElemTransformFlag) |= 0x04u;
        *reinterpret_cast<uint8_t*>(b + kOffElemSelfTfDirty)    = 1u;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// ---- Native cmui_kernel primitives ----

void* GetControlRootElement(void* control) {
    if (!control || g_exeBase == 0) return nullptr;
    uint64_t buf[8] = {};
    void** slot = reinterpret_cast<FnGetRootElement>(g_exeBase + kRvaGetRootElement)(
        control, reinterpret_cast<void**>(buf));
    return slot ? *slot : nullptr;
}

void SetElemVisible(void* elem, bool vis) {
    if (!elem || g_exeBase == 0) return;
    reinterpret_cast<FnUiSetBool>(g_exeBase + kRvaUiSetVisible)(elem, vis ? 1u : 0u);
}

void SetElemPosSize(void* elem, float x, float y, float w, float h) {
    if (!elem || g_exeBase == 0) return;
    auto fnMargin = reinterpret_cast<FnUiSetMargin>(g_exeBase + kRvaUiSetMargin);
    auto fnSetW   = reinterpret_cast<FnUiSetFloat>(g_exeBase + kRvaUiSetWidth);
    auto fnSetH   = reinterpret_cast<FnUiSetFloat>(g_exeBase + kRvaUiSetHeight);
    fnMargin(elem, kMarginLeft, x);
    fnMargin(elem, kMarginTop, y);
    fnSetW(elem, std::max(0.0f, w));
    fnSetH(elem, std::max(0.0f, h));
}

void SetElemPos(void* elem, float x, float y) {
    if (!elem || g_exeBase == 0) return;
    auto fnMargin = reinterpret_cast<FnUiSetMargin>(g_exeBase + kRvaUiSetMargin);
    fnMargin(elem, kMarginLeft, x);
    fnMargin(elem, kMarginTop, y);
}

void SetElemRotationZ(void* elem, float degrees) {
    if (!elem || g_exeBase == 0) return;
    reinterpret_cast<FnUiSetFloat>(g_exeBase + kRvaUiSetRotationZ)(elem, degrees);
}

void SetElemOpacity(void* elem, float opacity) {
    if (!elem || g_exeBase == 0) return;
    reinterpret_cast<FnUiSetFloat>(g_exeBase + kRvaUiSetOpacity)(elem, opacity);
}

bool SafeHasNonZeroMargins(void* elem, float threshold = 1.0f) {
    if (!elem) return false;
    __try {
        uintptr_t b = reinterpret_cast<uintptr_t>(elem);
        float mT = *reinterpret_cast<const float*>(b + kOffElemMarginTop);
        float mB = *reinterpret_cast<const float*>(b + kOffElemMarginBottom);
        float mL = *reinterpret_cast<const float*>(b + kOffElemMarginLeft);
        float mR = *reinterpret_cast<const float*>(b + kOffElemMarginRight);
        return (std::fabs(mT) + std::fabs(mB) + std::fabs(mL) + std::fabs(mR)) > threshold;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void* FindAncestorWithMargins(void* startElem, void* stopAncestor, int maxHops = 5) {
    void* cur = startElem;
    for (int hop = 0; hop < maxHops && cur; ++hop) {
        void* p = nullptr;
        if (!SafeReadPtr(reinterpret_cast<uintptr_t>(cur) + kOffElemParent, &p) || !p || p == stopAncestor) break;
        if (SafeHasNonZeroMargins(p)) return p;
        cur = p;
    }
    return nullptr;
}

void SafePropagatePreviewDirtyUpTree(void* startParent, bool layout, bool transform, bool visual) {
    if (!startParent) return;
    __try {
        void* cur = startParent;
        for (int hop = 0; hop < 32 && cur; ++hop) {
            uintptr_t cb = reinterpret_cast<uintptr_t>(cur);
            if (cb < 0x10000) break;
            if (layout) {
                *reinterpret_cast<uint8_t*>(cb + kOffElemChildLayoutDirty) = 1u;
                const float w = *reinterpret_cast<const float*>(cb + kOffElemWidth);
                const float h = *reinterpret_cast<const float*>(cb + kOffElemHeight);
                if (w < 0.0f || h < 0.0f) {
                    *reinterpret_cast<uint8_t*>(cb + kOffElemLayoutDirty) = 1u;
                }
            }
            if (transform) {
                *reinterpret_cast<uint8_t*>(cb + kOffElemChildTfDirty) = 1u;
            }
            if (visual) {
                *reinterpret_cast<uint8_t*>(cb + kOffElemChildVisualDirty) = 1u;
            }
            cur = *reinterpret_cast<void* const*>(cb + kOffElemParent);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

bool SafeWriteElemAlignMargins(void* elem, uint8_t hAlign, uint8_t vAlign,
                               float mTop, float mBot, float mLeft, float mRight) {
    if (!elem || g_exeBase == 0) return false;
    auto fnLock   = reinterpret_cast<FnElemMutexOp>(g_exeBase + kRvaElemLock);
    auto fnUnlock = reinterpret_cast<FnElemMutexOp>(g_exeBase + kRvaElemUnlock);
    bool locked = false;
    void* mutexField = nullptr;
    void* parent = nullptr;
    __try {
        uintptr_t b = reinterpret_cast<uintptr_t>(elem);
        uintptr_t csPtr = *reinterpret_cast<const uintptr_t*>(b + kOffElemMutex);
        if (csPtr >= 0x10000) {
            mutexField = reinterpret_cast<void*>(b + kOffElemMutex);
            fnLock(mutexField);
            locked = true;
        }
        if (hAlign != 0xFFu) *reinterpret_cast<uint8_t*>(b + kOffElemHAlign) = hAlign;
        if (vAlign != 0xFFu) *reinterpret_cast<uint8_t*>(b + kOffElemVAlign) = vAlign;
        *reinterpret_cast<float*>(b + kOffElemMarginTop)      = mTop;
        *reinterpret_cast<float*>(b + kOffElemMarginBottom)   = mBot;
        *reinterpret_cast<float*>(b + kOffElemMarginLeft)     = mLeft;
        *reinterpret_cast<float*>(b + kOffElemMarginRight)    = mRight;
        *reinterpret_cast<uint8_t*>(b + kOffElemTransformFlag) |= 0x04u;
        *reinterpret_cast<uint8_t*>(b + kOffElemLayoutDirty)   = 1u;
        *reinterpret_cast<uint8_t*>(b + kOffElemSelfTfDirty)   = 1u;
        parent = *reinterpret_cast<void* const*>(b + kOffElemParent);
        if (locked) {
            fnUnlock(mutexField);
            locked = false;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (locked && mutexField) fnUnlock(mutexField);
        return false;
    }
    SafePropagatePreviewDirtyUpTree(parent ? parent : elem, true, true, false);
    return true;
}

bool SafeWriteElemFullLayout(void* elem, void* parent,
                             uint8_t hAlign, uint8_t vAlign,
                             float mTop, float mBot, float mLeft, float mRight,
                             float scaleX, float scaleY, float pivotX, float pivotY) {
    if (!elem || g_exeBase == 0) return false;
    auto fnLock   = reinterpret_cast<FnElemMutexOp>(g_exeBase + kRvaElemLock);
    auto fnUnlock = reinterpret_cast<FnElemMutexOp>(g_exeBase + kRvaElemUnlock);
    bool locked = false;
    void* mutexField = nullptr;
    __try {
        uintptr_t b = reinterpret_cast<uintptr_t>(elem);
        uintptr_t csPtr = *reinterpret_cast<const uintptr_t*>(b + kOffElemMutex);
        if (csPtr >= 0x10000) {
            mutexField = reinterpret_cast<void*>(b + kOffElemMutex);
            fnLock(mutexField);
            locked = true;
        }
        *reinterpret_cast<uint8_t*>(b + kOffElemHAlign)       = hAlign;
        *reinterpret_cast<uint8_t*>(b + kOffElemVAlign)       = vAlign;
        *reinterpret_cast<float*>(b + kOffElemMarginTop)      = mTop;
        *reinterpret_cast<float*>(b + kOffElemMarginBottom)   = mBot;
        *reinterpret_cast<float*>(b + kOffElemMarginLeft)     = mLeft;
        *reinterpret_cast<float*>(b + kOffElemMarginRight)    = mRight;
        *reinterpret_cast<float*>(b + kOffElemScaleX)         = scaleX;
        *reinterpret_cast<float*>(b + kOffElemScaleY)         = scaleY;
        *reinterpret_cast<float*>(b + kOffElemPivotX)         = pivotX;
        *reinterpret_cast<float*>(b + kOffElemPivotY)         = pivotY;
        *reinterpret_cast<uint8_t*>(b + kOffElemTransformFlag) |= 0x04u;
        *reinterpret_cast<uint8_t*>(b + kOffElemLayoutDirty)   = 1u;
        *reinterpret_cast<uint8_t*>(b + kOffElemSelfTfDirty)   = 1u;
        if (locked) {
            fnUnlock(mutexField);
            locked = false;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (locked && mutexField) fnUnlock(mutexField);
        return false;
    }
    SafePropagatePreviewDirtyUpTree(parent ? parent : elem, true, true, false);
    return true;
}

void SetRectColour(void* rectElem, uint32_t rgba) {
    if (!rectElem) return;
    SafeWriteUInt32(reinterpret_cast<uintptr_t>(rectElem) + kOffRectColour, rgba);
    SafeWriteUInt8(reinterpret_cast<uintptr_t>(rectElem) + kOffElemVisualDirty, 1u);
    void* parent = nullptr;
    if (SafeReadPtr(reinterpret_cast<uintptr_t>(rectElem) + kOffElemParent, &parent) && parent) {
        SafePropagatePreviewDirtyUpTree(parent, false, false, true);
    }
}

void SetTextString(void* textElem, const char* text) {
    if (!textElem || !text) return;
    void* vtPtr = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(textElem), &vtPtr) || !vtPtr) return;
    void* fnPtr = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(vtPtr) + 0x38, &fnPtr) || !fnPtr) return;
    reinterpret_cast<FnTextElemSetText>(fnPtr)(textElem, text);
}

void* InstantiateTemplateInto(void* parentElem, const char* templateId, const char* instanceId) {
    if (!parentElem || !templateId || !instanceId || g_exeBase == 0) return nullptr;

    auto fnInitRef    = reinterpret_cast<FnInitTemplateRef>(g_exeBase + kRvaInitTemplateRef);
    auto fnInitBldr   = reinterpret_cast<FnInitTemplateBuilder>(g_exeBase + kRvaInitTemplateBuilder);
    auto fnSetStr     = reinterpret_cast<FnSetEngineString>(g_exeBase + kRvaSetEngineString);
    auto fnBuild      = reinterpret_cast<FnBuildTemplate>(g_exeBase + kRvaBuildTemplate);
    auto fnDestroyBld = reinterpret_cast<FnDestroyTemplateBldr>(g_exeBase + kRvaDestroyTemplateBuilder);
    auto fnAttach     = reinterpret_cast<FnAttachChildElement>(g_exeBase + kRvaAttachChildElement);
    auto fnGetAlloc   = reinterpret_cast<FnGetUiAllocator>(g_exeBase + kRvaGetUiAllocator);

    uint64_t tplHash = 0;
    fnInitRef(&tplHash, templateId);

    alignas(16) uint8_t builder[0x180] = {};
    fnInitBldr(builder, &tplHash);
    fnSetStr(builder + 0x10, instanceId);
    builder[0x38] = 0; // left
    builder[0x39] = 0; // top

    void* tmpElem = nullptr;
    void** builtSlot = fnBuild(builder, &tmpElem);
    void* newElem = builtSlot ? *builtSlot : nullptr;
    if (builtSlot) *builtSlot = nullptr;

    void* attached = nullptr;
    if (newElem) {
        void* ownership = newElem;
        attached = fnAttach(parentElem, &ownership);
        if (ownership != nullptr) {
            void* alloc = fnGetAlloc();
            if (alloc) {
                auto** objVt = *reinterpret_cast<void***>(ownership);
                using FnDtor = void(*)(void*, int);
                reinterpret_cast<FnDtor>(objVt[1])(ownership, 0);
                auto** allocVt = *reinterpret_cast<void***>(alloc);
                using FnFree = void(*)(void*, void*);
                reinterpret_cast<FnFree>(allocVt[2])(alloc, ownership);
            }
        }
    }

    fnDestroyBld(builder);
    return attached;
}

void* FindFirstRectElement(void* elem, int depth = 0) {
    if (!elem || depth > 4 || g_exeBase == 0) return nullptr;
    void* vtPtr = nullptr;
    if (SafeReadPtr(reinterpret_cast<uintptr_t>(elem), &vtPtr) &&
        reinterpret_cast<uintptr_t>(vtPtr) == (g_exeBase + kRvaRectElementVTable)) {
        return elem;
    }
    void* beginPtr = nullptr;
    void* endPtr = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(elem) + kOffElemChildrenBegin, &beginPtr)) return nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(elem) + kOffElemChildrenEnd, &endPtr)) return nullptr;
    if (!beginPtr || !endPtr || endPtr <= beginPtr) return nullptr;

    auto** cur = reinterpret_cast<void**>(beginPtr);
    auto** end = reinterpret_cast<void**>(endPtr);
    if (end - cur > 16) return nullptr;
    for (; cur < end; ++cur) {
        if (*cur) {
            if (void* hit = FindFirstRectElement(*cur, depth + 1)) return hit;
        }
    }
    return nullptr;
}

RectHandle CreateSolidRect(void* parentElem, uint32_t colour) {
    RectHandle h{};
    if (!parentElem) return h;
    char idBuf[40]{};
    std::snprintf(idBuf, sizeof(idBuf), "__glmod_hudpv_r%u", ++g_pv.idCounter);
    h.wrapper = InstantiateTemplateInto(parentElem, "season_reward_level_pill", idBuf);
    if (!h.wrapper) return h;
    h.rect = FindFirstRectElement(h.wrapper);
    if (h.rect) {
        SetRectColour(h.rect, colour);
    }
    SetElemVisible(h.wrapper, false);
    return h;
}

TextHandle CreateLabelText(void* parentElem, float scale) {
    TextHandle h{};
    if (!parentElem) return h;
    char idBuf[40]{};
    std::snprintf(idBuf, sizeof(idBuf), "__glmod_hudpv_t%u", ++g_pv.idCounter);
    h.wrapper = InstantiateTemplateInto(parentElem, "objective_entry", idBuf);
    if (!h.wrapper) return h;
    h.text = reinterpret_cast<FnFindChildById>(g_exeBase + kRvaFindChildById)(h.wrapper, "objective_text");
    SafeWriteScaleAndPivot(h.wrapper, scale, scale, 0.0f, 0.0f);
    if (g_exeBase != 0) {
        reinterpret_cast<FnMarkDirty>(g_exeBase + kRvaMarkTransformDirty)(h.wrapper);
    }
    SetElemVisible(h.wrapper, false);
    return h;
}

void UpdateRect(const RectHandle& h, float x, float y, float w, float hPx, uint32_t colour, bool vis) {
    if (!h.wrapper) return;
    if (!vis) {
        SetElemVisible(h.wrapper, false);
        return;
    }
    SetElemPosSize(h.wrapper, x, y, w, hPx);
    if (h.rect && h.rect != h.wrapper) {
        SetElemPosSize(h.rect, 0.0f, 0.0f, w, hPx);
    }
    if (h.rect) {
        SetRectColour(h.rect, colour);
    }
    SetElemVisible(h.wrapper, true);
}

void UpdateTether(const RectHandle& h, float x0, float y0, float x1, float y1, float thickness, uint32_t colour, bool vis) {
    if (!h.wrapper) return;
    float dx = x1 - x0;
    float dy = y1 - y0;
    float len = std::sqrt(dx * dx + dy * dy);
    if (!vis || len < 3.0f) {
        SetElemVisible(h.wrapper, false);
        return;
    }
    float angleDeg = std::atan2(dy, dx) * (180.0f / 3.1415926535f);
    SafeWriteScaleAndPivot(h.wrapper, 1.0f, 1.0f, 0.0f, 0.5f);
    SetElemPosSize(h.wrapper, x0, y0 - thickness * 0.5f, len, thickness);
    if (h.rect && h.rect != h.wrapper) {
        SetElemPosSize(h.rect, 0.0f, 0.0f, len, thickness);
    }
    if (h.rect) {
        SetRectColour(h.rect, colour);
    }
    SetElemRotationZ(h.wrapper, angleDeg);
    SetElemVisible(h.wrapper, true);
}

void BuildBoxVisual(void* parentElem, BoxVisual& box, bool withFill, bool withLabel, float labelScale) {
    if (withFill) {
        box.fill = CreateSolidRect(parentElem, kColCardIdleFill);
    }
    box.borderTop   = CreateSolidRect(parentElem, kColCardIdleBorder);
    box.borderBot   = CreateSolidRect(parentElem, kColCardIdleBorder);
    box.borderLeft  = CreateSolidRect(parentElem, kColCardIdleBorder);
    box.borderRight = CreateSolidRect(parentElem, kColCardIdleBorder);
    if (withLabel) {
        box.label = CreateLabelText(parentElem, labelScale);
    }
}

void HideBoxVisual(const BoxVisual& box) {
    if (box.fill.wrapper)        SetElemVisible(box.fill.wrapper, false);
    if (box.borderTop.wrapper)   SetElemVisible(box.borderTop.wrapper, false);
    if (box.borderBot.wrapper)   SetElemVisible(box.borderBot.wrapper, false);
    if (box.borderLeft.wrapper)  SetElemVisible(box.borderLeft.wrapper, false);
    if (box.borderRight.wrapper) SetElemVisible(box.borderRight.wrapper, false);
    if (box.label.wrapper)       SetElemVisible(box.label.wrapper, false);
}

void UpdateBoxVisual(const BoxVisual& box,
                     float x, float y, float w, float h,
                     float borderPx,
                     uint32_t fillCol, uint32_t borderCol,
                     const char* labelText,
                     bool showFill,
                     bool vis) {
    if (!vis || w < 2.0f || h < 2.0f) {
        HideBoxVisual(box);
        return;
    }
    if (box.fill.wrapper) {
        UpdateRect(box.fill, x, y, w, h, fillCol, showFill);
    }
    UpdateRect(box.borderTop,   x, y, w, borderPx, borderCol, true);
    UpdateRect(box.borderBot,   x, y + std::max(0.0f, h - borderPx), w, borderPx, borderCol, true);
    UpdateRect(box.borderLeft,  x, y, borderPx, h, borderCol, true);
    UpdateRect(box.borderRight, x + std::max(0.0f, w - borderPx), y, borderPx, h, borderCol, true);

    if (box.label.wrapper && box.label.text) {
        if (labelText && labelText[0] != '\0') {
            SetTextString(box.label.text, labelText);
            SetElemPos(box.label.wrapper, x + borderPx + 4.0f, y + borderPx + 2.0f);
            SetElemVisible(box.label.wrapper, true);
        } else {
            SetElemVisible(box.label.wrapper, false);
        }
    }
}

// ---- Real native HUD element preview instances ----

void* FindChild(void* parent, const char* id) {
    if (!parent || !id || g_exeBase == 0) return nullptr;
    return reinterpret_cast<FnFindChildById>(g_exeBase + kRvaFindChildById)(parent, id);
}

void SetChildText(void* root, const char* childId, const char* text) {
    if (void* e = FindChild(root, childId)) {
        SetTextString(e, text);
    }
}

void SetChildVisible(void* root, const char* childId, bool vis) {
    if (void* e = FindChild(root, childId)) {
        SetElemVisible(e, vis);
    }
}

void SetupEntrantRowPreview(void* row, const char* pos, const char* name, const char* gap,
                            bool showTeammate, bool showNemesis) {
    if (!row) return;
    SetChildText(row, "player_position", pos);
    SetChildText(row, "player_name", name);
    SetChildText(row, "player_result", gap);
    SetChildVisible(row, "system_icon", false);
    SetChildVisible(row, "friend_icon", false);
    SetChildVisible(row, "challenger_icon", false);
    SetChildVisible(row, "objective_icon", false);
    if (void* tmIcon = FindChild(row, "teammate_icon")) {
        SetElemVisible(tmIcon, showTeammate);
        if (showTeammate) {
            if (void* r = FindChild(tmIcon, "driver_icon")) SetRectColour(r, kColTeammateIcon);
        }
    }
    if (void* nemIcon = FindChild(row, "nemesis_icon")) {
        SetElemVisible(nemIcon, showNemesis);
        if (showNemesis) {
            if (void* r = FindChild(nemIcon, "driver_icon")) SetRectColour(r, kColNemesisIcon);
        }
    }
}

void* CreateRealHudLayerContainer(void* root) {
    if (!root) return nullptr;
    char idBuf[40]{};
    std::snprintf(idBuf, sizeof(idBuf), "__glmod_hudpv_rl%u", ++g_pv.idCounter);
    void* c = InstantiateTemplateInto(root, "proximity_markers_base", idBuf);
    if (c) {
        SetElemPosSize(c, 0.0f, 0.0f, kUiRefWidth, kUiRefHeight);
        SetElemVisible(c, false);
    }
    return c;
}

void* CreateRealHudSlotElement(RealHudLayer& layer, int slot) {
    if (!layer.container || slot < 0 || slot >= HUD_ELEM_COUNT) return nullptr;
    static constexpr const char* kTemplates[HUD_ELEM_COUNT] = {
        "car_instruments",            // Speedometer
        "minimap",                    // MiniMap
        "session_standings",          // RacePositions
        "lap_info",                   // Timing
        nullptr,                      // Proximity (handled via RealHudLayer::proxMarkers[3])
        "flashback_info",             // FlashbackCounter
        "commands",                   // TeammateControls (D-pad popup)
        "drift_combo",                // DriftScore
        "objectives_hud",             // Objectives
        "racecraft_section",          // Racecraft
        "racecraft_banked_section",   // BankedRacecraft
        "message_general",            // Messages
        "session_standings_teammate", // TeammateInfo (teammate bar)
    };
    if (!kTemplates[slot]) return nullptr;

    char idBuf[48]{};
    std::snprintf(idBuf, sizeof(idBuf), "__glmod_hudpv_e%d_%u", slot, ++g_pv.idCounter);
    void* el = InstantiateTemplateInto(layer.container, kTemplates[slot], idBuf);
    if (!el) return nullptr;

    auto fnSetW = reinterpret_cast<FnUiSetFloat>(g_exeBase + kRvaUiSetWidth);
    auto fnSetH = reinterpret_cast<FnUiSetFloat>(g_exeBase + kRvaUiSetHeight);

    switch (slot) {
    case HUD_ELEM_SPEEDOMETER: {
        layer.speedoDlc3Bg = FindChild(el, "dlc3_dial_bg");
        if (layer.speedoDlc3Bg) {
            SetElemVisible(layer.speedoDlc3Bg, false);
        }
        layer.lastSpeedoDlc3 = false;
        layer.lastSpeedoBoost = false;
        void* rpmDial = FindChild(el, "rpm_dial_texture");
        layer.speedoRpmDial = rpmDial;
        if (rpmDial) {
            float rMT = 0.0f, rMB = 0.0f, rML = 0.0f, rMR = 0.0f;
            GetSpeedoNormMargins(false, false, &rMT, &rMB, &rML, &rMR, nullptr, nullptr, nullptr, nullptr);
            SafeWriteElemAlignMargins(rpmDial, 2u, 2u, rMT, rMB, rML, rMR);

            // Spawn authentic RPM dial notches (0..10 major ticks with upright numbers + half-ticks)
            constexpr uint32_t kColRedline = MakeRGBA(235, 58, 52, 255);
            for (int k = 0; k <= 10; ++k) {
                const float ang = -135.0f + static_cast<float>(k) * 22.5f;
                char nId[48]{};
                std::snprintf(nId, sizeof(nId), "__glmod_hudpv_nb%d_%u", k, ++g_pv.idCounter);
                if (void* nb = InstantiateTemplateInto(rpmDial, "default_notch_big", nId)) {
                    if (void* np = FindChild(nb, "rpm_notch_parent")) {
                        SetElemRotationZ(np, ang);
                    }
                    if (k >= 8) {
                        if (void* nr = FindChild(nb, "rpm_notch_parent.rpm_notch")) {
                            SetRectColour(nr, kColRedline);
                        }
                    }
                    if (void* nt = FindChild(nb, "rpm_notch_parent.rpm_notch_text")) {
                        char numBuf[8]{};
                        std::snprintf(numBuf, sizeof(numBuf), "%d", k);
                        SetTextString(nt, numBuf);
                        SetElemRotationZ(nt, -ang);
                    }
                }
                if (k < 10) {
                    char sId[48]{};
                    std::snprintf(sId, sizeof(sId), "__glmod_hudpv_ns%d_%u", k, ++g_pv.idCounter);
                    if (void* ns = InstantiateTemplateInto(rpmDial, "default_notch_small", sId)) {
                        if (void* np = FindChild(ns, "rpm_notch_parent")) {
                            SetElemRotationZ(np, ang + 11.25f);
                        }
                        if (k >= 8) {
                            if (void* nr = FindChild(ns, "rpm_notch_parent.rpm_notch")) {
                                SetRectColour(nr, kColRedline);
                            }
                        }
                    }
                }
            }
        }
        SetChildVisible(el, "rpm_dial_texture.mechanical_dmg_indicator", false);
        SetChildVisible(el, "rpm_dial_texture.engine_dmg_indicator", false);
        SetChildText(el, "rpm_dial_texture.current_gear", "4");
        SetChildText(el, "rpm_dial_texture.vehicle_speed_100", "1");
        SetChildText(el, "rpm_dial_texture.vehicle_speed_10", "8");
        SetChildText(el, "rpm_dial_texture.vehicle_speed_1", "6");
        SetChildText(el, "rpm_dial_texture.speed_unit", "KPH");
        SetChildText(el, "rpm_dial_texture.odometer_10000", "0");
        SetChildText(el, "rpm_dial_texture.odometer_1000", "1");
        SetChildText(el, "rpm_dial_texture.odometer_100", "2");
        SetChildText(el, "rpm_dial_texture.odometer_10", "4");
        SetChildText(el, "rpm_dial_texture.odometer_1", "5");
        SetChildText(el, "rpm_dial_texture.odometer_tenth_1", "8");
        SetChildText(el, "rpm_dial_texture.odometer_tenth_2", "8");
        SetChildText(el, "rpm_dial_texture.turbo_dial.turbo_min", "0");
        SetChildText(el, "rpm_dial_texture.turbo_dial.turbo_max", "2");
        break;
    }

    case HUD_ELEM_MINIMAP:
        fnSetW(el, 256.0f);
        fnSetH(el, 256.0f);
        SetChildVisible(el, "minimap_mask", false);
        layer.minimapDlc3Bg = FindChild(el, "dlc3_map_bg");
        if (layer.minimapDlc3Bg) {
            SetElemVisible(layer.minimapDlc3Bg, false);
        }
        layer.lastMinimapDlc3 = false;
        {
            const auto& hlCfg = GetSettings().hudLayout;
            layer.minimapBg = FindChild(el, "minimap_bg");
            if (layer.minimapBg) {
                const float op = std::clamp(hlCfg.minimapBgOpacityPct,
                                            kHudMinimapBgOpacityMinPct,
                                            kHudMinimapBgOpacityMaxPct) * 0.01f;
                SetElemOpacity(layer.minimapBg, op);
            }
            layer.minimapStyleApplied = EnsureMinimapTextureStyle(g_exeBase, el, hlCfg.minimapType);
        }
        layer.minimapStyleAttempts = 1;
        if (void* icons = FindChild(el, "minimap_driver_icons")) {
            static constexpr uint32_t kDotCols[4] = {
                kColNemesisIcon, kColTeammateIcon, kColMinimapRival, kColMinimapRival
            };

            for (size_t i = 0; i < 12; ++i) {
                layer.minimapTrackSegs[i] = CreateSolidRect(icons, kColMinimapTrack);
            }
            layer.minimapSf = CreateSolidRect(icons, kColMinimapStart);
            for (size_t i = 0; i < 4; ++i) {
                layer.minimapDots[i] = CreateSolidRect(icons, kDotCols[i]);
            }

            // Player arrow heading up main straight
            char arrowId[48]{};
            std::snprintf(arrowId, sizeof(arrowId), "__glmod_hudpv_ma%u", ++g_pv.idCounter);
            if (void* arrow = InstantiateTemplateInto(icons, "proximity_marker", arrowId)) {
                fnSetW(arrow, 36.0f);
                fnSetH(arrow, 24.0f);
                if (void* piv = FindChild(arrow, "pivot")) {
                    fnSetW(piv, 36.0f);
                    fnSetH(piv, 24.0f);
                    SafeWriteElemAlignMargins(piv, 0u, 0u, 0.0f, 0.0f, 0.0f, 0.0f);
                }
                SetChildVisible(arrow, "pivot.arrow0", false);
                SetChildVisible(arrow, "pivot.arrow2", false);
                SetChildVisible(arrow, "pivot.nemesis_icon", false);
                SetChildVisible(arrow, "pivot.team_icon", false);
                SetChildVisible(arrow, "pivot.challenger_icon", false);
                SetChildVisible(arrow, "pivot.friend_icon", false);
                SafeWriteElemAlignMargins(arrow, 0u, 0u, 178.0f, 0.0f, 176.0f, 0.0f);
                layer.minimapArrow = arrow;
            }
            layer.lastMinimapRadiusPct = -1.0f;
            layer.lastMinimapIconScale = -1.0f;
            layer.lastMinimapType = HUD_MINIMAP_TYPE_COUNT;
            layer.lastMinimapAutoRotate = true;
            layer.lastMinimapBgOpacityPct = -1.0f;
        }
        break;

    case HUD_ELEM_RACE_POSITIONS:
        SetChildText(el, "player_position", "4TH");
        SetupEntrantRowPreview(FindChild(el, "first_player"),   "01", "VALENTIN MANZI", "-01.245", false, false);
        SetupEntrantRowPreview(FindChild(el, "surrounding_01"), "03", "LAURI DIXON",    "-00.412", true,  false);
        SetupEntrantRowPreview(FindChild(el, "surrounding_02"), "04", "DRIVER 22",      "",        false, false);
        SetupEntrantRowPreview(FindChild(el, "surrounding_03"), "05", "MARCEL NEUNER",  "+00.388", false, true);
        SetupEntrantRowPreview(FindChild(el, "last_player"),    "12", "PRINCE VENTER",  "+04.920", false, false);
        SetChildVisible(el, "objective_driver", false);
        BindPerElemAlignState(g_exeBase, slot, el, layer.perElemAlign[slot]);
        break;

    case HUD_ELEM_TIMING:
        SetChildText(el, "lap_count", "2/3");
        SetChildText(el, "session_time_stacker.session_time_title", "Race");
        SetChildText(el, "session_time_stacker.session_time", "01:42.518");
        SetChildText(el, "current_lap_time_stacker.current_lap_time_title", "Lap");
        SetChildText(el, "current_lap_time_stacker.current_lap_time", "00:48.104");
        SetChildText(el, "best_lap_stacker.best_lap_time_title", "Best");
        SetChildText(el, "best_lap_stacker.best_lap_time", "00:47.892");
        SetChildText(el, "split_control.split_time_stacker.split_time_title", "Split");
        SetChildText(el, "split_control.split_time_stacker.split_time", "-00.212");
        SetChildVisible(el, "session_time_stacker.session_time_empty", false);
        SetChildVisible(el, "current_lap_time_stacker.current_lap_time_empty", false);
        SetChildVisible(el, "best_lap_stacker.best_lap_time_empty", false);
        SetChildVisible(el, "session_time_remaining_stacker", false);
        BindPerElemAlignState(g_exeBase, slot, el, layer.perElemAlign[slot]);
        break;

    case HUD_ELEM_FLASHBACK_COUNTER:
        SetChildVisible(el, "progress_bar", false);
        SetChildVisible(el, "tooltip_resume", false);
        SetChildVisible(el, "flash", false);
        SetChildVisible(el, "infinity_texture", false);
        SetChildText(el, "flashbacks_remaining", "3");
        if (void* fbRem = FindChild(el, "flashbacks_remaining")) {
            void* p1 = nullptr;
            void* p2 = nullptr;
            if (SafeReadPtr(reinterpret_cast<uintptr_t>(fbRem) + kOffElemParent, &p1) && p1 && p1 != el) {
                SafeWriteElemAlignMargins(p1, 0u, 0u, 0.0f, 0.0f, 0.0f, 0.0f);
                if (SafeReadPtr(reinterpret_cast<uintptr_t>(p1) + kOffElemParent, &p2) && p2 && p2 != el) {
                    fnSetW(p2, -1.0f);
                    fnSetH(p2, -1.0f);
                    SafeWriteElemAlignMargins(p2, 0u, 0u, 0.0f, 0.0f, 0.0f, 0.0f);
                }
                BindPerElemAlignState(g_exeBase, slot, p1, layer.perElemAlign[slot]);
            }
        }
        break;

    case HUD_ELEM_TEAMMATE_CONTROLS: {
        // D-pad commands popup (220x140)
        if (void* nr = FindChild(el, "node_root")) {
            SafeWriteElemAlignMargins(nr, 0u, 0u, -30.0f, -30.0f, 0.0f, 0.0f);
        }
        SetChildVisible(el, "node_root.forward_icon_unavailable", false);
        SetChildVisible(el, "node_root.back_icon_unavailable", false);
        SetChildVisible(el, "node_root.left1_icon_unavailable", false);
        SetChildVisible(el, "node_root.left2_icon_unavailable", false);
        SetChildVisible(el, "node_root.right1_icon1_unavailable", false);
        SetChildVisible(el, "node_root.right2_icon_unavailable", false);
        break;
    }

    case HUD_ELEM_TEAMMATE_INFO: {
        SetChildVisible(el, "defend_icon", false);
        if (void* tmEnt = FindChild(el, "teammate_entrant")) {
            SetupEntrantRowPreview(tmEnt, "03", "LAURI DIXON", "", true, false);
            if (void* tmInner = FindAncestorWithMargins(tmEnt, el)) {
                SafeWriteElemAlignMargins(tmInner, 0xFFu, 0u, 0.0f, 0.0f, 0.0f, 0.0f);
            }
        }
        BindPerElemAlignState(g_exeBase, slot, el, layer.perElemAlign[slot]);
        break;
    }

    case HUD_ELEM_DRIFT_SCORE:
        fnSetW(el, 320.0f);
        fnSetH(el, 222.0f);
        if (void* r = FindChild(el, "base_ring"))  SafeWriteElemAlignMargins(r, 1u, 0u, 0.0f, 0.0f, 0.0f, 0.0f);
        if (void* r = FindChild(el, "fill_ring"))  SafeWriteElemAlignMargins(r, 1u, 0u, 0.0f, 0.0f, 0.0f, 0.0f);
        SetChildVisible(el, "fill_ring_flash", false);
        SetChildVisible(el, "next_multiplier", false);
        SetChildVisible(el, "combo", false);
        if (void* fm = FindChild(el, "first_multiplier")) {
            // Clear independent_from_parent_transform (+0x158) so multiplier follows drift_combo's rect & scale
            SafeWriteUInt8(reinterpret_cast<uintptr_t>(fm) + kOffElemIgnoreParentTf, 0u);
            SafeWriteElemAlignMargins(fm, 1u, 0u, 15.0f, 0.0f, 0.0f, 0.0f);
            SetTextString(fm, "X3");
        }
        if (void* ds = FindChild(el, "drift_score")) {
            SafeWriteUInt8(reinterpret_cast<uintptr_t>(ds) + kOffElemIgnoreParentTf, 0u);
            SafeWriteElemAlignMargins(ds, 1u, 0u, 109.0f, 0.0f, 0.0f, 0.0f);
            SetChildText(ds, "points", "42,500");
        }
        if (void* dr = FindChild(el, "drift_rating")) {
            SafeWriteElemAlignMargins(dr, 1u, 0u, 178.0f, 0.0f, 0.0f, 0.0f);
            SetChildVisible(dr, "drift_rating_out", false);
            if (void* drIn = FindChild(dr, "drift_rating_in")) {
                SafeWriteElemAlignMargins(drIn, 1u, 0u, 0.0f, 0.0f, 0.0f, 0.0f);
                if (void* drTxt = FindChild(drIn, "drift_rating")) {
                    SetTextString(drTxt, "AMAZING DRIFT");
                    // Reset drift_rating.uitemplate's rect48 (default scale 3.5 -> 1.0) and NullElement3 (m.top 321 -> 0)
                    void* rect48 = nullptr;
                    if (SafeReadPtr(reinterpret_cast<uintptr_t>(drTxt) + kOffElemParent, &rect48) && rect48 && rect48 != drIn) {
                        SafeWriteScaleAndPivot(rect48, 1.0f, 1.0f, 0.5f, 0.5f);
                        SafeWriteElemAlignMargins(rect48, 1u, 0u, 0.0f, 0.0f, 0.0f, 0.0f);
                        void* null3 = nullptr;
                        if (SafeReadPtr(reinterpret_cast<uintptr_t>(rect48) + kOffElemParent, &null3) && null3 && null3 != drIn) {
                            SafeWriteElemAlignMargins(null3, 1u, 0u, 0.0f, 0.0f, 0.0f, 0.0f);
                        }
                    }
                }
            }
        }
        break;

    case HUD_ELEM_OBJECTIVES:
        if (void* objTitle = FindChild(el, "objectives_section_title")) {
            if (void* objInner = FindAncestorWithMargins(objTitle, el)) {
                SafeWriteElemAlignMargins(objInner, 0xFFu, 0u, 0.0f, 0.0f, 0.0f, 0.0f);
            }
        }
        SetChildText(el, "objectives_section_title.objectives_section_title_text", "OBJECTIVES");
        SetChildText(el, "bg_obj_01.objective_text_01", "FINISH IN TOP 3");
        SetChildText(el, "bg_obj_02.objective_text_02", "CLEAN LAP");
        if (void* ic1 = FindChild(el, "bg_obj_01.objective_icon_01")) SetRectColour(ic1, MakeRGBA(24, 134, 232, 220));
        if (void* ic2 = FindChild(el, "bg_obj_02.objective_icon_02")) SetRectColour(ic2, MakeRGBA(72, 224, 118, 220));
        SetChildVisible(el, "bg_obj_03", false);
        BindPerElemAlignState(g_exeBase, slot, el, layer.perElemAlign[slot]);
        break;

    case HUD_ELEM_RACECRAFT:
        if (void* rcScore = FindChild(el, "racecraft_score_section")) {
            if (void* rcInner = FindAncestorWithMargins(rcScore, el)) {
                SafeWriteElemAlignMargins(rcInner, 0xFFu, 0xFFu, 0.0f, 0.0f, 0.0f, 0.0f);
            }
        }
        SetChildText(el, "racecraft_score_section.racecraft_score", "1,500");
        if (void* rcEv = FindChild(el, "racecraft_event")) {
            SetElemOpacity(rcEv, 1.0f);
            SetChildText(el, "racecraft_event.racecraft_event_name", "OVERTAKE");
        }
        BindPerElemAlignState(g_exeBase, slot, el, layer.perElemAlign[slot]);
        break;

    case HUD_ELEM_BANKED_RACECRAFT:
        if (void* bs = FindChild(el, "racecraft_banked_score_section")) {
            SafeWriteElemAlignMargins(bs, 0xFFu, 0xFFu, 0.0f, 0.0f, 0.0f, 0.0f);
        }
        SetChildText(el, "racecraft_banked_score_section.racecraft_banked_score", "1,250");
        BindPerElemAlignState(g_exeBase, slot, el, layer.perElemAlign[slot]);
        break;

    case HUD_ELEM_MESSAGES:
        SetChildText(el, "bg.message_title", "PENALTY:");
        SetChildText(el, "bg.message_subtext", "TRACK LIMITS WARNING");
        BindPerElemAlignState(g_exeBase, slot, el, layer.perElemAlign[slot]);
        break;

    default:
        break;
    }

    SetElemVisible(el, false);
    return el;
}

void* CreateRealHudProximityMarker(RealHudLayer& layer, int idx) {
    if (!layer.container || g_exeBase == 0) return nullptr;
    char idBuf[48]{};
    std::snprintf(idBuf, sizeof(idBuf), "__glmod_hudpv_pm%d_%u", idx, ++g_pv.idCounter);
    void* el = InstantiateTemplateInto(layer.container, "proximity_marker", idBuf);
    if (!el) return nullptr;

    auto fnSetW = reinterpret_cast<FnUiSetFloat>(g_exeBase + kRvaUiSetWidth);
    auto fnSetH = reinterpret_cast<FnUiSetFloat>(g_exeBase + kRvaUiSetHeight);
    fnSetW(el, 64.0f);
    fnSetH(el, 44.0f);
    if (void* piv = FindChild(el, "pivot")) {
        fnSetW(piv, 64.0f);
        fnSetH(piv, 44.0f);
        SafeWriteElemAlignMargins(piv, 1u, 0u, 0.0f, 0.0f, 0.0f, 0.0f);
    }

    // 0: rear-left medium (2 arrows), 1: directly behind close (3 arrows), 2: rear-right nemesis (3 arrows + icon)
    if (idx == 0) {
        SetChildVisible(el, "pivot.arrow2", false);
    }
    SetChildVisible(el, "pivot.team_icon", false);
    SetChildVisible(el, "pivot.challenger_icon", false);
    SetChildVisible(el, "pivot.friend_icon", false);
    if (idx == 2) {
        if (void* nemIcon = FindChild(el, "pivot.nemesis_icon")) {
            SetElemRotationZ(nemIcon, 52.0f);
        }
    } else {
        SetChildVisible(el, "pivot.nemesis_icon", false);
    }

    SetElemVisible(el, false);
    return el;
}

void EnsureRealHudBuilt(RealHudLayer& layer) {
    if (layer.built || !layer.container) return;
    int okCount = 0;
    for (int i = 0; i < HUD_ELEM_COUNT; ++i) {
        if (i == HUD_ELEM_PROXIMITY) continue;
        layer.elems[i] = CreateRealHudSlotElement(layer, i);
        if (layer.elems[i]) ++okCount;
    }
    int proxBuilt = 0;
    for (int k = 0; k < 3; ++k) {
        layer.proxMarkers[k] = CreateRealHudProximityMarker(layer, k);
        if (layer.proxMarkers[k]) ++proxBuilt;
    }
    if (proxBuilt == 3) ++okCount;
    layer.built = true;
    LogInfo("[HUDPreview] Built %d/%d real native HUD preview elements.", okCount, HUD_ELEM_COUNT);
}

void HideRealHudLayer(RealHudLayer& layer) {
    for (void* m : layer.proxMarkers) {
        if (m) SetElemVisible(m, false);
    }
    if (layer.container) {
        SetElemVisible(layer.container, false);
    }
}

void ResolvePreviewSlotAlign(const HudLayoutSettings& cfg, int slot, HudAnchor anchor,
                             uint8_t* outContentH, bool* outCenterLine, bool* outMirror) {
    const auto& elCfg = cfg.elements[slot];
    const HudSlotAlignKind kind = GetHudSlotAlignKind(slot);
    uint8_t contentH = ResolveHudContentHAlign(HUD_ALIGN_AUTO, anchor);
    bool centerLine = false;
    bool mirror = false;
    if (kind == HUD_ALIGN_KIND_ALIGN || kind == HUD_ALIGN_KIND_TIMING) {
        const HudContentAlign activeAlign = (cfg.enabled && elCfg.customized) ? elCfg.align : HUD_ALIGN_AUTO;
        contentH = ResolveHudContentHAlign(activeAlign, anchor);
        centerLine = (kind == HUD_ALIGN_KIND_TIMING) && (activeAlign == HUD_ALIGN_CENTER_LINE);
    } else if (kind == HUD_ALIGN_KIND_MIRROR) {
        const HudMirrorMode activeMir = (cfg.enabled && elCfg.customized) ? elCfg.mirror : HUD_MIRROR_AUTO;
        mirror = ResolveHudMirror(activeMir, anchor);
    }
    if (outContentH) *outContentH = contentH;
    if (outCenterLine) *outCenterLine = centerLine;
    if (outMirror) *outMirror = mirror;
}

// Reads the measured unscaled (width, height) of the preview Race Positions template once laid out,
// falling back to calibrated nominal dimensions before the first cmui_kernel layout pass completes.
void GetPreviewRacePositionsSize(const RealHudLayer* realHud, float* outW, float* outH, bool* outMeasured) {
    float rpW = 340.0f;
    float rpH = kHudElementSlots[HUD_ELEM_RACE_POSITIONS].nominalH;
    bool hasW = false;
    bool hasH = false;
    if (realHud && realHud->elems[HUD_ELEM_RACE_POSITIONS]) {
        float r[4] = {};
        if (SafeReadRect(realHud->elems[HUD_ELEM_RACE_POSITIONS], r)) {
            if (r[2] >= 120.0f && r[2] <= 520.0f) {
                rpW = r[2];
                hasW = true;
            }
            if (r[3] >= 120.0f && r[3] <= 360.0f) {
                rpH = r[3];
                hasH = true;
            }
        }
    }
    if (outW) *outW = rpW;
    if (outH) *outH = rpH;
    if (outMeasured) *outMeasured = (hasW && hasH);
}

// Computes the teammate status bar rect in preview pixel coordinates when docked
// (BelowControls or UnderRacePositions) so hovering/selecting Teammate Info highlights it.
bool GetDockedTeammateInfoPreviewRect(const HudLayoutSettings& cfg,
                                      const HudSolvedLayout& solved,
                                      const RealHudLayer* realHud,
                                      float originX, float originY,
                                      float unitToPx, float scaleRatio,
                                      float* outX, float* outY, float* outW, float* outH) {
    const HudTeammateInfoMode tmMode = cfg.enabled ? cfg.teammateInfoMode : HUD_TEAMMATE_BELOW_CONTROLS;
    if (tmMode == HUD_TEAMMATE_BELOW_CONTROLS) {
        const auto& sl = solved.slots[HUD_ELEM_TEAMMATE_CONTROLS];
        if (!sl.active) return false;
        const float vs = sl.effectiveScale * scaleRatio;
        *outX = originX + sl.resolved.x * unitToPx;
        *outW = sl.resolved.w * unitToPx;
        *outY = originY + sl.resolved.y * unitToPx + 148.0f * vs;
        *outH = 36.0f * vs;
        return true;
    }
    if (tmMode == HUD_TEAMMATE_UNDER_RACE_POSITIONS) {
        const auto& sl = solved.slots[HUD_ELEM_RACE_POSITIONS];
        if (!sl.active) return false;
        const float vs = sl.effectiveScale * scaleRatio;
        float rpH = kHudElementSlots[HUD_ELEM_RACE_POSITIONS].nominalH;
        GetPreviewRacePositionsSize(realHud, nullptr, &rpH, nullptr);
        *outX = originX + sl.resolved.x * unitToPx;
        *outW = sl.resolved.w * unitToPx;
        *outY = originY + sl.resolved.y * unitToPx + (rpH + 10.0f) * vs;
        *outH = 36.0f * vs;
        return true;
    }
    return false;
}

float ComputePreviewDriverIconGutter(HudDriverIconMode iconMode, uint8_t hAlign,
                                     float distFromLeftEdgePx, float distFromRightEdgePx,
                                     float visualScale) {
    if (iconMode == HUD_DRIVER_ICON_DEFAULT) {
        return 40.0f * visualScale;
    }
    if (iconMode == HUD_DRIVER_ICON_HANGING) {
        const float need = 38.0f * visualScale;
        if (hAlign == 0u) {
            return std::max(0.0f, need - distFromLeftEdgePx);
        }
        if (hAlign == 2u) {
            return std::max(0.0f, need - distFromRightEdgePx);
        }
    }
    return 0.0f;
}

void UpdateRealHudTeammateInfo(RealHudLayer& layer, const HudLayoutSettings& cfg,
                               const HudSolvedLayout& solved,
                               float originX, float originY, float unitToPx, float scaleRatio) {
    void* elem = layer.elems[HUD_ELEM_TEAMMATE_INFO];
    if (!elem || !layer.container) return;

    const HudTeammateInfoMode tmMode = cfg.enabled ? cfg.teammateInfoMode : HUD_TEAMMATE_BELOW_CONTROLS;
    const HudDriverIconMode iconMode = cfg.enabled ? cfg.driverIconMode : HUD_DRIVER_ICON_DEFAULT;
    if (tmMode == HUD_TEAMMATE_OFF) {
        SetElemVisible(elem, false);
        return;
    }

    const float fullW = solved.virtW * unitToPx;
    float dockL = 0.0f, dockR = 0.0f, dockCx = 0.0f, dockT = 0.0f;
    float visualScale = 1.0f;
    uint8_t dockH = 0u;
    float spineInset = 0.0f;
    float rpMeasuredW = 340.0f;
    bool alignUnderCenterBlock = false;

    if (tmMode == HUD_TEAMMATE_BELOW_CONTROLS) {
        const auto& sl = solved.slots[HUD_ELEM_TEAMMATE_CONTROLS];
        if (!sl.active) { SetElemVisible(elem, false); return; }
        const HudAnchor anchor = (cfg.enabled && cfg.elements[HUD_ELEM_TEAMMATE_CONTROLS].customized)
            ? cfg.elements[HUD_ELEM_TEAMMATE_CONTROLS].anchor
            : kHudElementSlots[HUD_ELEM_TEAMMATE_CONTROLS].defaultAnchor;
        ResolvePreviewSlotAlign(cfg, HUD_ELEM_TEAMMATE_CONTROLS, anchor, &dockH, nullptr, nullptr);
        visualScale = sl.effectiveScale * scaleRatio;
        dockL = originX + sl.resolved.x * unitToPx;
        dockR = dockL + sl.resolved.w * unitToPx;
        dockCx = (dockL + dockR) * 0.5f;
        dockT = originY + sl.resolved.y * unitToPx + 148.0f * visualScale;
        spineInset = ComputePreviewDriverIconGutter(iconMode, dockH, dockL - originX, (originX + fullW) - dockR, visualScale);
    } else if (tmMode == HUD_TEAMMATE_UNDER_RACE_POSITIONS) {
        const auto& sl = solved.slots[HUD_ELEM_RACE_POSITIONS];
        if (!sl.active) { SetElemVisible(elem, false); return; }
        const HudAnchor anchor = (cfg.enabled && cfg.elements[HUD_ELEM_RACE_POSITIONS].customized)
            ? cfg.elements[HUD_ELEM_RACE_POSITIONS].anchor
            : kHudElementSlots[HUD_ELEM_RACE_POSITIONS].defaultAnchor;
        ResolvePreviewSlotAlign(cfg, HUD_ELEM_RACE_POSITIONS, anchor, &dockH, nullptr, nullptr);
        visualScale = sl.effectiveScale * scaleRatio;
        dockL = originX + sl.resolved.x * unitToPx;
        dockR = dockL + sl.resolved.w * unitToPx;
        dockCx = (dockL + dockR) * 0.5f;

        float rpH = kHudElementSlots[HUD_ELEM_RACE_POSITIONS].nominalH;
        bool rpMeasured = false;
        GetPreviewRacePositionsSize(&layer, &rpMeasuredW, &rpH, &rpMeasured);
        if (!rpMeasured || dockH != layer.lastRpDockH || iconMode != layer.lastRpIconMode) {
            // Re-sync once after cmui_kernel finishes measuring Race Positions' new width/height
            g_pv.measuredSyncFrames = std::max(g_pv.measuredSyncFrames, 2);
            layer.lastRpDockH = dockH;
            layer.lastRpIconMode = iconMode;
        }
        dockT = originY + sl.resolved.y * unitToPx + (rpH + 10.0f) * visualScale;
        spineInset = ComputePreviewDriverIconGutter(iconMode, dockH, dockL - originX, (originX + fullW) - dockR, visualScale);
        // In Center mode, Race Positions centers its widest-row block and keeps every entrant flush-left inside it;
        // match that left column edge instead of independently centering the narrower teammate row.
        alignUnderCenterBlock = (dockH == 1u);
    } else {
        // HUD_TEAMMATE_FLOATING
        const auto& sl = solved.slots[HUD_ELEM_TEAMMATE_INFO];
        if (!sl.active) { SetElemVisible(elem, false); return; }
        const HudAnchor anchor = (cfg.enabled && cfg.elements[HUD_ELEM_TEAMMATE_INFO].customized)
            ? cfg.elements[HUD_ELEM_TEAMMATE_INFO].anchor
            : kHudElementSlots[HUD_ELEM_TEAMMATE_INFO].defaultAnchor;
        ResolvePreviewSlotAlign(cfg, HUD_ELEM_TEAMMATE_INFO, anchor, &dockH, nullptr, nullptr);
        visualScale = sl.effectiveScale * scaleRatio;
        dockL = originX + sl.resolved.x * unitToPx;
        dockR = dockL + sl.resolved.w * unitToPx;
        dockCx = (dockL + dockR) * 0.5f;
        dockT = originY + sl.resolved.y * unitToPx;
        spineInset = ComputePreviewDriverIconGutter(iconMode, dockH, dockL - originX, (originX + fullW) - dockR, visualScale);
    }

    const uint8_t elemH = alignUnderCenterBlock ? 0u : dockH;
    ApplyPerElemAlignment(g_exeBase, layer.perElemAlign[HUD_ELEM_TEAMMATE_INFO], elemH, false, false, iconMode, 0u);
    if (RefreshPerElemDynamicIcons(g_exeBase, layer.perElemAlign[HUD_ELEM_TEAMMATE_INFO])) {
        g_pv.measuredSyncFrames = std::max(g_pv.measuredSyncFrames, 2);
    }

    float rowML = 0.0f, rowMR = 0.0f;
    float rowPivX = (elemH == 0u) ? 0.0f : ((elemH == 1u) ? 0.5f : 1.0f);
    if (alignUnderCenterBlock) {
        rowML = dockCx - (rpMeasuredW * 0.5f) * visualScale;
        rowMR = -rowML;
    } else if (elemH == 0u) {
        rowML = dockL + spineInset;
        rowMR = -rowML;
    } else if (elemH == 1u) {
        float dx = dockCx - (kUiRefWidth * 0.5f);
        rowML = 0.5f * dx;
        rowMR = -0.5f * dx;
    } else {
        rowMR = kUiRefWidth - (dockR - spineInset);
        rowML = -rowMR;
    }
    SafeWriteElemFullLayout(elem, layer.container, elemH, 0u,
                            dockT, -dockT, rowML, rowMR,
                            visualScale, visualScale, rowPivX, 0.0f);
    SetElemVisible(elem, true);
}

void UpdateRealHudMinimapContents(RealHudLayer& layer, const HudLayoutSettings& cfg) {
    if (cfg.minimapType != layer.lastMinimapType) {
        layer.minimapStyleApplied = false;
        layer.minimapStyleAttempts = 0;
    }
    if (!layer.minimapStyleApplied && layer.minimapStyleAttempts < 30 && layer.elems[HUD_ELEM_MINIMAP]) {
        ++layer.minimapStyleAttempts;
        layer.minimapStyleApplied = EnsureMinimapTextureStyle(g_exeBase, layer.elems[HUD_ELEM_MINIMAP], cfg.minimapType);
    }
    const float radPct = std::clamp(cfg.minimapRadiusPct, kHudMinimapRadiusMinPct, kHudMinimapRadiusMaxPct);
    const float iconScale = ComputeHudMinimapIconScale(cfg);
    const float bgOpacityPct = std::clamp(cfg.minimapBgOpacityPct,
                                          kHudMinimapBgOpacityMinPct,
                                          kHudMinimapBgOpacityMaxPct);
    const bool wantDlc3Map = IsActiveHudDlc3() && (cfg.minimapType == HUD_MINIMAP_TYPE_DEFAULT);
    if (std::fabs(radPct - layer.lastMinimapRadiusPct) < 0.25f &&
        std::fabs(iconScale - layer.lastMinimapIconScale) < 0.004f &&
        cfg.minimapType == layer.lastMinimapType &&
        cfg.minimapAutoRotate == layer.lastMinimapAutoRotate &&
        std::fabs(bgOpacityPct - layer.lastMinimapBgOpacityPct) < 0.25f &&
        wantDlc3Map == layer.lastMinimapDlc3) {
        return;
    }
    layer.lastMinimapRadiusPct = radPct;
    layer.lastMinimapIconScale = iconScale;
    layer.lastMinimapType = cfg.minimapType;
    layer.lastMinimapAutoRotate = cfg.minimapAutoRotate;
    layer.lastMinimapBgOpacityPct = bgOpacityPct;
    layer.lastMinimapDlc3 = wantDlc3Map;

    if (layer.minimapBg) {
        SetElemOpacity(layer.minimapBg, bgOpacityPct * 0.01f);
    }
    if (layer.minimapDlc3Bg) {
        SetElemVisible(layer.minimapDlc3Bg, wantDlc3Map);
        if (wantDlc3Map) {
            SetElemOpacity(layer.minimapDlc3Bg, std::clamp(bgOpacityPct / kHudMinimapBgOpacityDefaultPct, 0.0f, 1.0f));
        }
    }

    static constexpr float kTrackPts[12][2] = {
        {194.0f, 214.0f}, {194.0f, 118.0f}, {182.0f,  74.0f}, {152.0f,  52.0f},
        {104.0f,  52.0f}, { 68.0f,  72.0f}, { 64.0f, 110.0f}, { 98.0f, 134.0f},
        {128.0f, 152.0f}, {118.0f, 192.0f}, { 84.0f, 218.0f}, {148.0f, 224.0f},
    };
    struct DotPos { float x, y; uint32_t col; };
    static constexpr DotPos kDots[4] = {
        {166.0f,  60.0f, kColNemesisIcon},
        {126.0f,  52.0f, kColTeammateIcon},
        { 84.0f,  60.0f, kColMinimapRival},
        {104.0f, 138.0f, kColMinimapRival},
    };

    // Zoom track & icon anchor points around circuit center (expand Full View to the square boundary)
    static constexpr float kSrcCx = 128.0f;
    static constexpr float kSrcCy = 138.0f;
    const bool isFullView = (cfg.minimapType == HUD_MINIMAP_TYPE_FULL_VIEW);
    const float srcCx = isFullView ? 129.0f : kSrcCx;
    const float srcCy = kSrcCy;
    const float dstCx = 128.0f;
    const float dstCy = isFullView ? 128.0f : kSrcCy;
    const float zoom = isFullView ? 1.38f : (100.0f / radPct);
    const float trackRotDeg = (!isFullView && !cfg.minimapAutoRotate) ? 35.0f : 0.0f;
    const float trackRotRad = trackRotDeg * (3.14159265f / 180.0f);
    const float cosR = std::cos(trackRotRad);
    const float sinR = std::sin(trackRotRad);

    auto mapPt = [srcCx, srcCy, dstCx, dstCy, zoom, cosR, sinR](float x, float y, float* ox, float* oy) {
        const float dx = (x - srcCx) * zoom;
        const float dy = (y - srcCy) * zoom;
        *ox = dstCx + dx * cosR - dy * sinR;
        *oy = dstCy + dx * sinR + dy * cosR;
    };

    const float strokeW = std::clamp(4.0f * std::sqrt(zoom), 1.5f, 4.0f);
    for (size_t i = 0; i < 12; ++i) {
        const size_t j = (i + 1) % 12;
        float x0, y0, x1, y1;
        mapPt(kTrackPts[i][0], kTrackPts[i][1], &x0, &y0);
        mapPt(kTrackPts[j][0], kTrackPts[j][1], &x1, &y1);
        UpdateTether(layer.minimapTrackSegs[i], x0, y0, x1, y1, strokeW, kColMinimapTrack, true);
    }

    float sfCx, sfCy;
    mapPt(194.0f, 170.0f, &sfCx, &sfCy);
    const float sfW = 22.0f * iconScale;
    const float sfH = std::max(2.0f, 4.0f * iconScale);
    UpdateRect(layer.minimapSf, sfCx - sfW * 0.5f, sfCy - sfH * 0.5f, sfW, sfH, kColMinimapStart, true);
    if (layer.minimapSf.wrapper) {
        SetElemRotationZ(layer.minimapSf.wrapper, trackRotDeg);
    }

    const float dotSz = std::max(3.0f, 11.0f * iconScale);
    for (size_t i = 0; i < 4; ++i) {
        float dx, dy;
        mapPt(kDots[i].x, kDots[i].y, &dx, &dy);
        UpdateRect(layer.minimapDots[i], dx - dotSz * 0.5f, dy - dotSz * 0.5f, dotSz, dotSz, kDots[i].col, true);
    }

    if (layer.minimapArrow) {
        float ax, ay;
        float arrowRotDeg = trackRotDeg;
        if (isFullView) {
            mapPt(182.0f, 74.0f, &ax, &ay);
            arrowRotDeg = -35.0f;
        } else {
            mapPt(194.0f, 190.0f, &ax, &ay);
        }
        SafeWriteElemAlignMargins(layer.minimapArrow, 0u, 0u, ay - 12.0f, 0.0f, ax - 18.0f, 0.0f);
        SafeWriteScaleAndPivot(layer.minimapArrow, iconScale, iconScale, 0.5f, 0.5f);
        SetElemRotationZ(layer.minimapArrow, arrowRotDeg);
    }
}

void UpdateProximityPreview(RealHudLayer* realHud,
                            RectHandle (&arcSegs)[8],
                            RectHandle (&sideDots)[2],
                            BoxVisual& card,
                            const HudLayoutSettings& cfg,
                            float originX, float originY, float fullW, float fullH,
                            float uiScaleRatio,
                            bool showActual, bool isSel,
                            float minW, float minH,
                            float boxBorderPx, float arcThickness,
                            uint32_t idleFill, uint32_t idleBorder,
                            uint32_t selFill, uint32_t selBorder,
                            const char* label) {
    constexpr float kDegToRad = 3.1415926535f / 180.0f;
    const float proxScale = ComputeHudEffectiveScale(cfg, HUD_ELEM_PROXIMITY);
    const float ringCx = originX + fullW * 0.5f;
    const float ringCy = originY + fullH * 0.54f;
    const float radius = 360.0f * uiScaleRatio;

    const bool showArc = !showActual || isSel;
    const uint32_t arcCol = isSel ? selBorder : idleBorder;
    for (int s = 0; s < 8; ++s) {
        const float a0 = (-64.0f + 16.0f * static_cast<float>(s)) * kDegToRad;
        const float a1 = (-64.0f + 16.0f * static_cast<float>(s + 1)) * kDegToRad;
        const float x0 = ringCx - radius * std::sin(a0);
        const float y0 = ringCy + radius * std::cos(a0);
        const float x1 = ringCx - radius * std::sin(a1);
        const float y1 = ringCy + radius * std::cos(a1);
        UpdateTether(arcSegs[s], x0, y0, x1, y1, arcThickness, arcCol, showArc);
    }

    static constexpr float kMarkerAnglesDeg[3] = { 52.0f, 0.0f, -52.0f };
    if (showActual) {
        for (int k = 0; k < 2; ++k) {
            SetElemVisible(sideDots[k].wrapper, false);
        }
        if (realHud && realHud->container) {
            const float effS = proxScale * uiScaleRatio;
            for (int k = 0; k < 3; ++k) {
                void* m = realHud->proxMarkers[k];
                if (!m) continue;
                const float deg = kMarkerAnglesDeg[k];
                const float rad = deg * kDegToRad;
                const float mx = ringCx - radius * std::sin(rad);
                const float my = ringCy + radius * std::cos(rad);
                const float mL = mx - 32.0f;
                const float mT = my - 22.0f;
                SafeWriteElemFullLayout(m, realHud->container, 0u, 0u,
                                        mT, -mT, mL, -mL,
                                        effS, effS, 0.5f, 0.5f);
                SetElemRotationZ(m, deg);
                SetElemVisible(m, true);
            }
        }
        if (isSel) {
            const float hw = 84.0f * proxScale * uiScaleRatio;
            const float hh = 56.0f * proxScale * uiScaleRatio;
            UpdateBoxVisual(card, ringCx - hw * 0.5f, (ringCy + radius) - hh * 0.5f, hw, hh,
                            boxBorderPx, kColRealSelFill, selBorder, nullptr, true, true);
        } else {
            HideBoxVisual(card);
        }
        return;
    }

    const uint32_t dotCol = isSel ? selBorder : idleBorder;
    const float dotSz = std::max(6.0f, 22.0f * proxScale * uiScaleRatio);
    static constexpr float kSideAngles[2] = { 52.0f, -52.0f };
    for (int k = 0; k < 2; ++k) {
        const float deg = kSideAngles[k];
        const float rad = deg * kDegToRad;
        const float mx = ringCx - radius * std::sin(rad);
        const float my = ringCy + radius * std::cos(rad);
        SafeWriteScaleAndPivot(sideDots[k].wrapper, 1.0f, 1.0f, 0.5f, 0.5f);
        UpdateRect(sideDots[k], mx - dotSz * 0.5f, my - dotSz * 0.5f, dotSz, dotSz, dotCol, true);
        SetElemRotationZ(sideDots[k].wrapper, deg);
    }

    const float bw = std::max(minW, 96.0f * proxScale * uiScaleRatio);
    const float bh = std::max(minH, 46.0f * proxScale * uiScaleRatio);
    UpdateBoxVisual(card, ringCx - bw * 0.5f, (ringCy + radius) - bh * 0.5f, bw, bh,
                    boxBorderPx, isSel ? selFill : idleFill, isSel ? selBorder : idleBorder,
                    label, true, true);
}

void UpdateRealHudSlot(RealHudLayer& layer, const HudLayoutSettings& cfg, int slot,
                       float x, float y, float w, float h,
                       float originX, float fullW,
                       float visualScale, HudAnchor anchor, bool vis) {
    if (slot == HUD_ELEM_TEAMMATE_INFO) return; // Handled by UpdateRealHudTeammateInfo for all 4 modes
    void* elem = layer.elems[slot];
    if (!elem || !layer.container) return;
    if (!vis || w < 2.0f || h < 2.0f || visualScale <= 0.01f) {
        SetElemVisible(elem, false);
        return;
    }

    const HudSlotAlignKind alignKind = GetHudSlotAlignKind(slot);
    const HudDriverIconMode iconMode = cfg.enabled ? cfg.driverIconMode : HUD_DRIVER_ICON_DEFAULT;
    uint8_t contentH = 0u;
    bool centerLine = false;
    bool mirror = false;
    ResolvePreviewSlotAlign(cfg, slot, anchor, &contentH, &centerLine, &mirror);

    uint8_t hAlign = 0u;
    uint8_t vAlign = 0u;
    float pivX = 0.0f;
    float pivY = 0.0f;
    switch (anchor) {
        case HUD_ANCHOR_TOP_LEFT:      hAlign = 0u; vAlign = 0u; pivX = 0.0f; pivY = 0.0f; break;
        case HUD_ANCHOR_TOP_CENTER:    hAlign = 1u; vAlign = 0u; pivX = 0.5f; pivY = 0.0f; break;
        case HUD_ANCHOR_TOP_RIGHT:     hAlign = 2u; vAlign = 0u; pivX = 1.0f; pivY = 0.0f; break;
        case HUD_ANCHOR_CENTER_LEFT:   hAlign = 0u; vAlign = 1u; pivX = 0.0f; pivY = 0.5f; break;
        case HUD_ANCHOR_CENTER_RIGHT:  hAlign = 2u; vAlign = 1u; pivX = 1.0f; pivY = 0.5f; break;
        case HUD_ANCHOR_BOTTOM_LEFT:   hAlign = 0u; vAlign = 2u; pivX = 0.0f; pivY = 1.0f; break;
        case HUD_ANCHOR_BOTTOM_CENTER: hAlign = 1u; vAlign = 2u; pivX = 0.5f; pivY = 1.0f; break;
        case HUD_ANCHOR_BOTTOM_RIGHT:  hAlign = 2u; vAlign = 2u; pivX = 1.0f; pivY = 1.0f; break;
        default: break;
    }

    if (alignKind == HUD_ALIGN_KIND_ALIGN || alignKind == HUD_ALIGN_KIND_TIMING) {
        hAlign = contentH;
        pivX = (contentH == 0u) ? 0.0f : ((contentH == 1u) ? 0.5f : 1.0f);
    }

    if (slot == HUD_ELEM_RACE_POSITIONS && cfg.enabled && cfg.teammateInfoMode == HUD_TEAMMATE_UNDER_RACE_POSITIONS) {
        vAlign = 0u;
        pivY = 0.0f;
    }

    if (alignKind != HUD_ALIGN_KIND_NONE) {
        ApplyPerElemAlignment(g_exeBase, layer.perElemAlign[slot], contentH, centerLine, mirror, iconMode, vAlign);
        if (slot == HUD_ELEM_RACE_POSITIONS &&
            RefreshPerElemDynamicIcons(g_exeBase, layer.perElemAlign[slot])) {
            g_pv.measuredSyncFrames = std::max(g_pv.measuredSyncFrames, 2);
        }
    }

    if (slot == HUD_ELEM_SPEEDOMETER) {
        const bool wantDlc3  = IsActiveHudDlc3();
        const bool wantBoost = IsActiveHudSpeedoBoost();
        if (wantDlc3 != layer.lastSpeedoDlc3 || wantBoost != layer.lastSpeedoBoost) {
            layer.lastSpeedoDlc3  = wantDlc3;
            layer.lastSpeedoBoost = wantBoost;
            float rMT = 0.0f, rMB = 0.0f, rML = 0.0f, rMR = 0.0f;
            float dMT = 0.0f, dMB = 0.0f, dML = 0.0f, dMR = 0.0f;
            GetSpeedoNormMargins(wantBoost, wantDlc3, &rMT, &rMB, &rML, &rMR, &dMT, &dMB, &dML, &dMR);
            if (layer.speedoDlc3Bg) {
                SetElemVisible(layer.speedoDlc3Bg, wantDlc3);
                SafeWriteElemAlignMargins(layer.speedoDlc3Bg, 2u, 2u, dMT, dMB, dML, dMR);
            }
            if (layer.speedoRpmDial) {
                SafeWriteElemAlignMargins(layer.speedoRpmDial, 2u, 2u, rMT, rMB, rML, rMR);
            }
        }
    }

    if (slot == HUD_ELEM_MINIMAP) {
        UpdateRealHudMinimapContents(layer, cfg);
    }

    if (slot == HUD_ELEM_TEAMMATE_CONTROLS) {
        // commands (220x140 D-pad popup) at top [y .. y+140*S], aligned horizontally to contentH inside [x..x+w]
        const float cmdW = 220.0f * visualScale;
        float cmdX = x;
        if (contentH == 1u) {
            cmdX = x + (w - cmdW) * 0.5f;
        } else if (contentH == 2u) {
            cmdX = (x + w) - cmdW;
        }
        SafeWriteElemFullLayout(elem, layer.container, 0u, 0u,
                                y, -y, cmdX, -cmdX,
                                visualScale, visualScale, 0.0f, 0.0f);
        SetElemVisible(elem, true);
        return;
    }

    float leftGutter = 0.0f;
    float rightGutter = 0.0f;
    if (slot == HUD_ELEM_DRIFT_SCORE) {
        hAlign = 0u; vAlign = 0u; pivX = 0.0f; pivY = 0.0f;
    } else if (slot == HUD_ELEM_RACE_POSITIONS) {
        const float g = ComputePreviewDriverIconGutter(iconMode, hAlign, x - originX, (originX + fullW) - (x + w), visualScale);
        if (hAlign == 0u) leftGutter  = g;
        if (hAlign == 2u) rightGutter = g;
    }

    float mL = 0.0f, mR = 0.0f;
    if (hAlign == 0u) {
        mL = x + leftGutter;
        mR = -mL;
    } else if (hAlign == 1u) {
        float dx = (x + w * 0.5f) - (kUiRefWidth * 0.5f);
        mL = 0.5f * dx;
        mR = -0.5f * dx;
    } else {
        mR = kUiRefWidth - (x + w - rightGutter);
        mL = -mR;
    }

    float mT = 0.0f, mB = 0.0f;
    if (vAlign == 0u) {
        mT = y;
        mB = -mT;
    } else if (vAlign == 1u) {
        float dy = (y + h * 0.5f) - (kUiRefHeight * 0.5f);
        mT = 0.5f * dy;
        mB = -0.5f * dy;
    } else {
        mB = kUiRefHeight - (y + h);
        mT = -mB;
    }

    SafeWriteElemFullLayout(elem, layer.container, hAlign, vAlign, mT, mB, mL, mR,
                            visualScale, visualScale, pivX, pivY);

    SetElemVisible(elem, true);
}

void EnsurePanelBuilt() {
    if (g_pv.panel.built || !g_pv.screenRoot) return;
    void* root = g_pv.screenRoot;
    auto& p = g_pv.panel;

    p.bg          = CreateSolidRect(root, kColPanelBg);
    p.crossH      = CreateSolidRect(root, kColCrosshair);
    p.crossV      = CreateSolidRect(root, kColCrosshair);
    p.safeLeft    = CreateSolidRect(root, kColSafeGuide);
    p.safeRight   = CreateSolidRect(root, kColSafeGuide);
    p.borderTop   = CreateSolidRect(root, kColPanelBorder);
    p.borderBot   = CreateSolidRect(root, kColPanelBorder);
    p.borderLeft  = CreateSolidRect(root, kColPanelBorder);
    p.borderRight = CreateSolidRect(root, kColPanelBorder);
    BuildBoxVisual(root, p.safeZoneBox, false, false, 0.56f);
    p.realHud.container = CreateRealHudLayerContainer(root);

    for (int s = 0; s < 8; ++s) {
        p.proxArcSegs[s] = CreateSolidRect(root, kColCardIdleBorder);
    }
    for (int k = 0; k < 2; ++k) {
        p.proxSideDots[k] = CreateSolidRect(root, kColCardIdleBorder);
    }
    for (int i = 0; i < HUD_ELEM_COUNT; ++i) {
        BuildBoxVisual(root, p.cards[i], true, true, 0.56f);
    }
    BuildBoxVisual(root, p.ghost, false, false, 0.56f);
    p.tether = CreateSolidRect(root, kColTether);

    for (int a = 0; a < HUD_ANCHOR_COUNT; ++a) {
        p.anchorDots[a] = CreateSolidRect(root, kColAnchorIdle);
    }

    p.built = true;
}

void EnsureFullscreenBuilt() {
    if (g_pv.fs.built || !g_pv.screenRoot) return;
    void* root = g_pv.screenRoot;
    auto& f = g_pv.fs;

    BuildBoxVisual(root, f.safeZoneBox, false, false, 0.85f);
    f.realHud.container = CreateRealHudLayerContainer(root);
    for (int s = 0; s < 8; ++s) {
        f.proxArcSegs[s] = CreateSolidRect(root, kColFsIdleBorder);
    }
    for (int k = 0; k < 2; ++k) {
        f.proxSideDots[k] = CreateSolidRect(root, kColFsIdleBorder);
    }
    for (int i = 0; i < HUD_ELEM_COUNT; ++i) {
        BuildBoxVisual(root, f.cards[i], true, true, 0.85f);
    }
    BuildBoxVisual(root, f.ghost, false, false, 0.85f);
    f.tether    = CreateSolidRect(root, kColTether);
    f.anchorDot = CreateSolidRect(root, kColAnchorActive);

    f.built = true;
}

void HidePanel() {
    if (!g_pv.panel.built) return;
    auto& p = g_pv.panel;
    SetElemVisible(p.bg.wrapper, false);
    SetElemVisible(p.crossH.wrapper, false);
    SetElemVisible(p.crossV.wrapper, false);
    SetElemVisible(p.safeLeft.wrapper, false);
    SetElemVisible(p.safeRight.wrapper, false);
    SetElemVisible(p.borderTop.wrapper, false);
    SetElemVisible(p.borderBot.wrapper, false);
    SetElemVisible(p.borderLeft.wrapper, false);
    SetElemVisible(p.borderRight.wrapper, false);
    HideBoxVisual(p.safeZoneBox);
    HideRealHudLayer(p.realHud);
    SetElemVisible(p.tether.wrapper, false);
    HideBoxVisual(p.ghost);
    for (int a = 0; a < HUD_ANCHOR_COUNT; ++a) {
        SetElemVisible(p.anchorDots[a].wrapper, false);
    }
    for (int s = 0; s < 8; ++s) {
        SetElemVisible(p.proxArcSegs[s].wrapper, false);
    }
    for (int k = 0; k < 2; ++k) {
        SetElemVisible(p.proxSideDots[k].wrapper, false);
    }
    for (int i = 0; i < HUD_ELEM_COUNT; ++i) {
        HideBoxVisual(p.cards[i]);
    }
}

void HideFullscreen() {
    if (!g_pv.fs.built) return;
    auto& f = g_pv.fs;
    HideBoxVisual(f.safeZoneBox);
    HideRealHudLayer(f.realHud);
    SetElemVisible(f.anchorDot.wrapper, false);
    SetElemVisible(f.tether.wrapper, false);
    HideBoxVisual(f.ghost);
    for (int s = 0; s < 8; ++s) {
        SetElemVisible(f.proxArcSegs[s].wrapper, false);
    }
    for (int k = 0; k < 2; ++k) {
        SetElemVisible(f.proxSideDots[k].wrapper, false);
    }
    for (int i = 0; i < HUD_ELEM_COUNT; ++i) {
        HideBoxVisual(f.cards[i]);
    }
}

} // namespace

void InitHudLayoutPreview(uintptr_t exeBase) {
    g_exeBase = exeBase;
    g_pv.Clear();
}

void ResetHudLayoutPreviewForScreen(void* screen) {
    g_pv.Clear();
    g_pv.currentScreen = screen;
}

void HideHudLayoutPreview() {
    if (!g_pv.visible) return;
    HidePanel();
    HideFullscreen();
    g_pv.visible = false;
    g_pv.measuredSyncFrames = 0;
}

bool HudLayoutPreviewNeedsMeasuredSync() {
    return g_pv.visible && g_pv.measuredSyncFrames > 0;
}

void UpdateHudLayoutPreview(void* screen,
                            const HudLayoutSettings& cfg,
                            int selectedSlot,
                            int editedSlot,
                            HudEditAxis editedAxis) {
    if (!screen || g_exeBase == 0) return;

    if (g_pv.currentScreen != screen) {
        g_pv.Clear();
        g_pv.currentScreen = screen;
    }

    if (cfg.previewMode == HUD_PREVIEW_OFF) {
        HideHudLayoutPreview();
        return;
    }

    if (g_pv.measuredSyncFrames > 0) {
        --g_pv.measuredSyncFrames;
    }

    if (!g_pv.screenRoot) {
        g_pv.screenRoot = GetControlRootElement(screen);
        if (!g_pv.screenRoot) return;
    }

    const bool hasSelection = (selectedSlot >= 0 && selectedSlot < HUD_ELEM_COUNT);

    const float aspect = GetHudViewportAspectRatio();
    // Show Drift Score in preview when selected/hovered (so user can position it from frontend),
    // otherwise omit it so standard-race overlap preview matches typical races.
    const bool includeDrift = (hasSelection && selectedSlot == HUD_ELEM_DRIFT_SCORE);
    const HudSolvedLayout solved = SolveHudLayout(
        cfg, aspect, includeDrift, editedSlot, editedAxis,
        IsActiveHudSpeedoBoost(), IsActiveHudDlc3());

    const bool showPanel  = HudPreviewShowsPanel(cfg.previewMode);
    const bool showFs     = HudPreviewShowsFullscreen(cfg.previewMode);
    const bool showActual = HudPreviewUsesActualHud(cfg.previewMode);

    HudAnchor selAnchor = HUD_ANCHOR_TOP_LEFT;
    float anchorAx = 0.0f, anchorAy = 0.0f;
    float pivotPx  = 0.0f, pivotPy  = 0.0f;
    if (hasSelection) {
        const auto& selCfg = cfg.elements[selectedSlot];
        selAnchor = (cfg.enabled && selCfg.customized)
            ? selCfg.anchor
            : kHudElementSlots[selectedSlot].defaultAnchor;
        GetHudAnchorScreenPoint(selAnchor, solved.safeZone, &anchorAx, &anchorAy);
        GetHudAnchorElementPivot(selAnchor, &pivotPx, &pivotPy);
    }

    // ---- 1. Scaled Panel Preview (right side inside smart_panel) ----
    if (showPanel) {
        EnsurePanelBuilt();
        auto& p = g_pv.panel;

        float scale = std::min(kPanelMaxW / solved.virtW, kPanelMaxH / solved.virtH);
        float cw = solved.virtW * scale;
        float ch = solved.virtH * scale;
        float cx = kPanelX + (kPanelMaxW - cw) * 0.5f;
        float cy = kPanelY;

        UpdateRect(p.bg,          cx, cy, cw, ch, kColPanelBg, true);
        UpdateRect(p.crossH,      cx, cy + ch * 0.5f, cw, 1.0f, kColCrosshair, true);
        UpdateRect(p.crossV,      cx + cw * 0.5f, cy, 1.0f, ch, kColCrosshair, true);

        // Ultrawide 16:9 guide lines when aspect > 1.85
        const bool isUltrawide = (solved.aspectRatio > 1.85f);
        if (isUltrawide) {
            float w169 = (100.0f * (16.0f / 9.0f)) * scale;
            float sx0 = cx + (cw - w169) * 0.5f;
            float sx1 = sx0 + w169;
            UpdateRect(p.safeLeft,  sx0, cy, 1.0f, ch, kColSafeGuide, true);
            UpdateRect(p.safeRight, sx1, cy, 1.0f, ch, kColSafeGuide, true);
        } else {
            SetElemVisible(p.safeLeft.wrapper, false);
            SetElemVisible(p.safeRight.wrapper, false);
        }

        UpdateRect(p.borderTop,   cx, cy, cw, 1.5f, kColPanelBorder, true);
        UpdateRect(p.borderBot,   cx, cy + ch - 1.5f, cw, 1.5f, kColPanelBorder, true);
        UpdateRect(p.borderLeft,  cx, cy, 1.5f, ch, kColPanelBorder, true);
        UpdateRect(p.borderRight, cx + cw - 1.5f, cy, 1.5f, ch, kColPanelBorder, true);

        // Safe Zone boundary box (shown when Safe Zone Width or Height < 100%)
        UpdateBoxVisual(
            p.safeZoneBox,
            cx + solved.safeZone.left * scale,
            cy + solved.safeZone.top * scale,
            solved.safeZone.width * scale,
            solved.safeZone.height * scale,
            1.5f, 0, kColSafeZoneBorder, nullptr, false,
            solved.safeZone.isInset);

        // Draw HUD elements (either actual native HUD templates or placeholder boxes)
        if (showActual) {
            EnsureRealHudBuilt(p.realHud);
            if (p.realHud.container) SetElemVisible(p.realHud.container, true);
        } else {
            HideRealHudLayer(p.realHud);
        }

        const float panelToUiRatio = scale / kUiPxPerUnit;
        for (int i = 0; i < HUD_ELEM_COUNT; ++i) {
            if (i == HUD_ELEM_PROXIMITY) continue;
            const auto& sl = solved.slots[i];
            const float rx = cx + sl.resolved.x * scale;
            const float ry = cy + sl.resolved.y * scale;
            const float rw = sl.resolved.w * scale;
            const float rh = sl.resolved.h * scale;

            if (!sl.active) {
                HideBoxVisual(p.cards[i]);
                if (showActual) UpdateRealHudSlot(p.realHud, cfg, i, rx, ry, rw, rh, cx, cw, 0.0f, HUD_ANCHOR_TOP_LEFT, false);
                continue;
            }

            const bool isSel = (hasSelection && i == selectedSlot);
            const bool isOverlapWarn = (sl.isOverlapping && !cfg.preventOverlap);
            const HudAnchor slotAnchor = (cfg.enabled && cfg.elements[i].customized)
                ? cfg.elements[i].anchor
                : kHudElementSlots[i].defaultAnchor;

            if (showActual) {
                UpdateRealHudSlot(p.realHud, cfg, i, rx, ry, rw, rh, cx, cw, sl.effectiveScale * panelToUiRatio, slotAnchor, true);
                if (isSel || isOverlapWarn) {
                    uint32_t fillCol = isOverlapWarn ? kColRealOverlapFill : kColRealSelFill;
                    uint32_t bdrCol  = isOverlapWarn ? kColCardOverlapBdr  : kColCardSelBorder;
                    float bdrPx      = isSel ? 2.5f : 1.5f;
                    UpdateBoxVisual(p.cards[i], rx, ry, rw, rh, bdrPx, fillCol, bdrCol, nullptr, true, true);
                } else {
                    HideBoxVisual(p.cards[i]);
                }
            } else {
                uint32_t fillCol = kColCardIdleFill;
                uint32_t bdrCol  = kColCardIdleBorder;
                float bdrPx = 1.0f;

                if (isOverlapWarn) {
                    fillCol = kColCardOverlapFill;
                    bdrCol  = kColCardOverlapBdr;
                    bdrPx   = isSel ? 2.5f : 1.5f;
                } else if (isSel) {
                    fillCol = kColCardSelFill;
                    bdrCol  = kColCardSelBorder;
                    bdrPx   = 2.5f;
                }

                UpdateBoxVisual(
                    p.cards[i], rx, ry, rw, rh,
                    bdrPx, fillCol, bdrCol,
                    kHudElementSlots[i].shortTag,
                    true, true);
            }
        }
        if (showActual) {
            UpdateRealHudTeammateInfo(p.realHud, cfg, solved, cx, cy, scale, panelToUiRatio);
        }
        UpdateProximityPreview(showActual ? &p.realHud : nullptr,
                               p.proxArcSegs, p.proxSideDots, p.cards[HUD_ELEM_PROXIMITY],
                               cfg, cx, cy, cw, ch, panelToUiRatio,
                               showActual, hasSelection && selectedSlot == HUD_ELEM_PROXIMITY,
                               44.0f, 22.0f,
                               (hasSelection && selectedSlot == HUD_ELEM_PROXIMITY) ? 2.5f : 1.0f, 1.5f,
                               kColCardIdleFill, kColCardIdleBorder,
                               kColCardSelFill, kColCardSelBorder,
                               kHudElementSlots[HUD_ELEM_PROXIMITY].shortTag);
        // Highlight docked Teammate Info bar when hovered/opened in BelowControls or UnderRacePositions mode
        if (hasSelection && selectedSlot == HUD_ELEM_TEAMMATE_INFO && !solved.slots[HUD_ELEM_TEAMMATE_INFO].active) {
            float tx = 0.0f, ty = 0.0f, tw = 0.0f, th = 0.0f;
            if (GetDockedTeammateInfoPreviewRect(cfg, solved, showActual ? &p.realHud : nullptr, cx, cy, scale, panelToUiRatio, &tx, &ty, &tw, &th)) {
                UpdateBoxVisual(p.cards[HUD_ELEM_TEAMMATE_INFO], tx, ty, tw, th,
                                2.5f, showActual ? kColRealSelFill : kColCardSelFill, kColCardSelBorder,
                                showActual ? nullptr : kHudElementSlots[HUD_ELEM_TEAMMATE_INFO].shortTag,
                                true, true);
            }
        }

        // Ghost outline & anchor tether only when a specific HUD element is highlighted/opened
        if (hasSelection) {
            const auto& selSlot = solved.slots[selectedSlot];
            UpdateBoxVisual(
                p.ghost,
                cx + selSlot.requested.x * scale,
                cy + selSlot.requested.y * scale,
                selSlot.requested.w * scale,
                selSlot.requested.h * scale,
                1.5f, 0, kColGhostBorder, nullptr, false,
                selSlot.active && selSlot.wasPushed);

            float tX0 = cx + anchorAx * scale;
            float tY0 = cy + anchorAy * scale;
            float tX1 = cx + (selSlot.resolved.x + selSlot.resolved.w * pivotPx) * scale;
            float tY1 = cy + (selSlot.resolved.y + selSlot.resolved.h * pivotPy) * scale;
            UpdateTether(p.tether, tX0, tY0, tX1, tY1, 1.5f, kColTether, selSlot.active);
        } else {
            HideBoxVisual(p.ghost);
            SetElemVisible(p.tether.wrapper, false);
        }

        // 8 Anchor markers on Safe Zone perimeter
        for (int a = 0; a < HUD_ANCHOR_COUNT; ++a) {
            float ax = 0.0f, ay = 0.0f;
            GetHudAnchorScreenPoint(static_cast<HudAnchor>(a), solved.safeZone, &ax, &ay);
            const bool isAct = (hasSelection && solved.slots[selectedSlot].active && static_cast<HudAnchor>(a) == selAnchor);
            float sz = isAct ? 9.0f : 5.0f;
            UpdateRect(
                p.anchorDots[a],
                cx + ax * scale - sz * 0.5f,
                cy + ay * scale - sz * 0.5f,
                sz, sz,
                isAct ? kColAnchorActive : kColAnchorIdle,
                true);
        }
    } else {
        HidePanel();
    }

    // ---- 2. Full-Screen 1:1 Translucent Ghost Overlay ----
    if (showFs) {
        EnsureFullscreenBuilt();
        auto& f = g_pv.fs;

        const float fullUiW = kUiRefHeight * solved.aspectRatio;
        const float originX = (kUiRefWidth - fullUiW) * 0.5f;

        UpdateBoxVisual(
            f.safeZoneBox,
            originX + solved.safeZone.left * kUiPxPerUnit,
            solved.safeZone.top * kUiPxPerUnit,
            solved.safeZone.width * kUiPxPerUnit,
            solved.safeZone.height * kUiPxPerUnit,
            2.0f, 0, kColSafeZoneBorder, nullptr, false,
            solved.safeZone.isInset);

        if (showActual) {
            EnsureRealHudBuilt(f.realHud);
            if (f.realHud.container) SetElemVisible(f.realHud.container, true);
        } else {
            HideRealHudLayer(f.realHud);
        }

        for (int i = 0; i < HUD_ELEM_COUNT; ++i) {
            if (i == HUD_ELEM_PROXIMITY) continue;
            const auto& sl = solved.slots[i];
            const float rx = originX + sl.resolved.x * kUiPxPerUnit;
            const float ry = sl.resolved.y * kUiPxPerUnit;
            const float rw = sl.resolved.w * kUiPxPerUnit;
            const float rh = sl.resolved.h * kUiPxPerUnit;

            if (!sl.active) {
                HideBoxVisual(f.cards[i]);
                if (showActual) UpdateRealHudSlot(f.realHud, cfg, i, rx, ry, rw, rh, originX, fullUiW, 0.0f, HUD_ANCHOR_TOP_LEFT, false);
                continue;
            }

            const bool isSel = (hasSelection && i == selectedSlot);
            const bool isOverlapWarn = (sl.isOverlapping && !cfg.preventOverlap);
            const HudAnchor slotAnchor = (cfg.enabled && cfg.elements[i].customized)
                ? cfg.elements[i].anchor
                : kHudElementSlots[i].defaultAnchor;

            if (showActual) {
                UpdateRealHudSlot(f.realHud, cfg, i, rx, ry, rw, rh, originX, fullUiW, sl.effectiveScale, slotAnchor, true);
                if (isSel || isOverlapWarn) {
                    uint32_t fillCol = isOverlapWarn ? kColRealOverlapFill : kColRealSelFill;
                    uint32_t bdrCol  = isOverlapWarn ? kColCardOverlapBdr  : kColFsSelBorder;
                    float bdrPx      = isSel ? 3.0f : 2.0f;
                    UpdateBoxVisual(f.cards[i], rx, ry, rw, rh, bdrPx, fillCol, bdrCol, nullptr, true, true);
                } else {
                    HideBoxVisual(f.cards[i]);
                }
            } else {
                uint32_t fillCol = kColFsIdleFill;
                uint32_t bdrCol  = kColFsIdleBorder;
                float bdrPx = 1.5f;

                if (isOverlapWarn) {
                    fillCol = kColCardOverlapFill;
                    bdrCol  = kColCardOverlapBdr;
                    bdrPx   = isSel ? 3.0f : 2.0f;
                } else if (isSel) {
                    fillCol = kColFsSelFill;
                    bdrCol  = kColFsSelBorder;
                    bdrPx   = 3.0f;
                }

                UpdateBoxVisual(
                    f.cards[i], rx, ry, rw, rh,
                    bdrPx, fillCol, bdrCol,
                    kHudElementSlots[i].label,
                    true, true);
            }
        }
        if (showActual) {
            UpdateRealHudTeammateInfo(f.realHud, cfg, solved, originX, 0.0f, kUiPxPerUnit, 1.0f);
        }
        UpdateProximityPreview(showActual ? &f.realHud : nullptr,
                               f.proxArcSegs, f.proxSideDots, f.cards[HUD_ELEM_PROXIMITY],
                               cfg, originX, 0.0f, fullUiW, kUiRefHeight, 1.0f,
                               showActual, hasSelection && selectedSlot == HUD_ELEM_PROXIMITY,
                               90.0f, 36.0f,
                               (hasSelection && selectedSlot == HUD_ELEM_PROXIMITY) ? 3.0f : 1.5f, 2.5f,
                               kColFsIdleFill, kColFsIdleBorder,
                               kColFsSelFill, kColFsSelBorder,
                               kHudElementSlots[HUD_ELEM_PROXIMITY].label);
        if (hasSelection && selectedSlot == HUD_ELEM_TEAMMATE_INFO && !solved.slots[HUD_ELEM_TEAMMATE_INFO].active) {
            float tx = 0.0f, ty = 0.0f, tw = 0.0f, th = 0.0f;
            if (GetDockedTeammateInfoPreviewRect(cfg, solved, showActual ? &f.realHud : nullptr, originX, 0.0f, kUiPxPerUnit, 1.0f, &tx, &ty, &tw, &th)) {
                UpdateBoxVisual(f.cards[HUD_ELEM_TEAMMATE_INFO], tx, ty, tw, th,
                                3.0f, showActual ? kColRealSelFill : kColFsSelFill, kColFsSelBorder,
                                showActual ? nullptr : kHudElementSlots[HUD_ELEM_TEAMMATE_INFO].label,
                                true, true);
            }
        }

        if (hasSelection) {
            const auto& selSlot = solved.slots[selectedSlot];
            UpdateBoxVisual(
                f.ghost,
                originX + selSlot.requested.x * kUiPxPerUnit,
                selSlot.requested.y * kUiPxPerUnit,
                selSlot.requested.w * kUiPxPerUnit,
                selSlot.requested.h * kUiPxPerUnit,
                2.0f, 0, kColGhostBorder, nullptr, false,
                selSlot.active && selSlot.wasPushed);

            float fAx = originX + anchorAx * kUiPxPerUnit;
            float fAy = anchorAy * kUiPxPerUnit;
            float fPx = originX + (selSlot.resolved.x + selSlot.resolved.w * pivotPx) * kUiPxPerUnit;
            float fPy = (selSlot.resolved.y + selSlot.resolved.h * pivotPy) * kUiPxPerUnit;
            UpdateTether(f.tether, fAx, fAy, fPx, fPy, 2.0f, kColTether, selSlot.active);
            UpdateRect(f.anchorDot, fAx - 6.0f, fAy - 6.0f, 12.0f, 12.0f, kColAnchorActive, selSlot.active);
        } else {
            HideBoxVisual(f.ghost);
            SetElemVisible(f.tether.wrapper, false);
            SetElemVisible(f.anchorDot.wrapper, false);
        }
    } else {
        HideFullscreen();
    }

    g_pv.visible = true;
}

} // namespace glmod
