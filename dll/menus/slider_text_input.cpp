#include "menus/slider_text_input.h"
#include "menus/options_combo_ui.h"
#include "core/logger.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace glmod {
namespace {

// Verified offline RVAs in GridLegends.exe (base 0x140000000, size 438845000)
constexpr uintptr_t kRvaGetRootElement            = 0x00293B90;
constexpr uintptr_t kRvaSetEngineString           = 0x00371F40;
constexpr uintptr_t kRvaSetSliderValue            = 0x003F6980; // void(void* slider, float val)
constexpr uintptr_t kRvaDestroyTemplateBuilder    = 0x008C1850;
constexpr uintptr_t kRvaAttachChildElement        = 0x008C9800;
constexpr uintptr_t kRvaFindChildById             = 0x008CE900;
constexpr uintptr_t kRvaUiIsEnabled               = 0x008D1260; // [elem + 0x26A]
constexpr uintptr_t kRvaUiIsVisible               = 0x008D1280; // [elem + 0x268]
constexpr uintptr_t kRvaBuildTemplate             = 0x008D3610;
constexpr uintptr_t kRvaUiMarkChildVisualDirty    = 0x008D4450;
constexpr uintptr_t kRvaUiSetHeight               = 0x008DF460;
constexpr uintptr_t kRvaUiSetEnabled              = 0x008DF5A0;
constexpr uintptr_t kRvaUiSetMargin               = 0x008DFB60;
constexpr uintptr_t kRvaUiSetVisible              = 0x008E3090;
constexpr uintptr_t kRvaUiSetWidth                = 0x008E33D0;
constexpr uintptr_t kRvaSliderSyncTrackAndDisplay = 0x008E8BA0; // void(void* slider)
constexpr uintptr_t kRvaInitTemplateBuilder       = 0x008EEFA0;
constexpr uintptr_t kRvaInitTemplateRef           = 0x008EF1B0;
constexpr uintptr_t kRvaInputGetCursorNorm        = 0x008F5DC0;
constexpr uintptr_t kRvaUiScreenNormToLocal       = 0x008DCB50; // float*(void* elem, float* outLocalNorm4, const float* cursorNorm4)
constexpr uintptr_t kRvaInputIsFocused            = 0x008F78C0;
constexpr uintptr_t kRvaGetUiAllocator            = 0x008F8250;
constexpr uintptr_t kRvaFocusSetFocus             = 0x00901560;
constexpr uintptr_t kRvaElemLockCS                = 0x00906640; // void(void* cs) on elem + 0x2A0
constexpr uintptr_t kRvaElemUnlockCS              = 0x00906950; // void(void* cs) on elem + 0x2A0

constexpr uintptr_t kRvaFloatSliderVTable         = 0x014D2038; // SliderExtendedControl<float>, 22 primary slots
constexpr uintptr_t kRvaUintSliderVTable          = 0x014E2A58; // SliderExtendedControl<uint32_t>, 22 primary slots
constexpr uintptr_t kRvaSliderTrackVTable         = 0x01555600; // SliderTrackBar, 21 primary slots
constexpr uintptr_t kRvaRectElementVTable         = 0x015570F8;
constexpr uintptr_t kRvaEmptyFloatFormatterVTable = 0x01A18140;
constexpr uintptr_t kRvaEmptyUintFormatterVTable  = 0x01A1B3C8;
constexpr uintptr_t kRvaEmptyUintOnChangeVTable   = 0x01A105E0;

constexpr uintptr_t kRvaActionCursorClick         = 0x01553C70; // HashedString { 0xefbd5b88, "cursor_click" }

// UIElement / Control / Slider offsets (verified offline)
constexpr uintptr_t kOffElemParent                = 0x028;
constexpr uintptr_t kOffElemRoot                  = 0x030; // UIElement* m_rootElement (verified in 0x8E50AF, 0x8E935E)
constexpr uintptr_t kOffElemChildrenBegin         = 0x038;
constexpr uintptr_t kOffElemChildrenEnd           = 0x040;
constexpr uintptr_t kOffElemEffectiveVisible      = 0x269;
constexpr uintptr_t kOffElemScissorMode           = 0x280; // uint32_t 1=outer, 2=inner (verified in 0x8E9341)
constexpr uintptr_t kOffElemCritSec               = 0x2A0;
constexpr uintptr_t kOffElemScreenRect            = 0x2D8; // float4 (x, y, w, h) in 1920x1080 UI space
constexpr uintptr_t kOffElemVisualDirty           = 0x300;
constexpr uintptr_t kOffElemHasTransform          = 0x303; // uint8_t bit 0 (verified in 0x8E507B, 0x8E900E, 0x8E9316)
constexpr uintptr_t kOffRectColour                = 0x310; // uint32_t 0xAABBGGRR
constexpr uintptr_t kOffTextElemFontStyle         = 0x3C8; // IFontStyle* (verified in 0x8D0061, 0x8D01CE)
constexpr uintptr_t kOffGlyphXOffset              = 0x040; // float (verified in 0x8FDC43)
constexpr uintptr_t kOffGlyphYOffset              = 0x044; // float (verified in 0x8FDC4E)
constexpr uintptr_t kOffGlyphWidth                = 0x048; // float (verified in 0x8FDC66)
constexpr uintptr_t kOffGlyphHeight               = 0x04C; // float (verified in 0x8FDC6B)
constexpr uintptr_t kOffGlyphXAdvance             = 0x050; // float (verified in 0x8FDC04)

constexpr uintptr_t kOffInputCtxFocusedElemPtr    = 0x008; // UIElement** (verified in 0x8F78C6)
constexpr uintptr_t kOffInputCtxMgr               = 0x010; // IUIInputProvider*

constexpr uintptr_t kOffTrackTrackBtn             = 0x188; // ButtonControl* (verified in 0x8E5257)
constexpr uintptr_t kOffTrackThumbBtn             = 0x190; // ButtonControl* (verified in 0x8E5267)
constexpr uintptr_t kOffBtnHoverPressBits         = 0x140; // uint8_t bit 1=hover, bit 2=pressed (verified in 0x8E525E)

constexpr uintptr_t kOffSliderTrack               = 0x198; // SliderTrackBar*
constexpr uintptr_t kOffSliderCurVal              = 0x1D0; // float or uint32_t
constexpr uintptr_t kOffSliderMinVal              = 0x1D8; // float or uint32_t
constexpr uintptr_t kOffSliderMaxVal              = 0x1DC; // float or uint32_t
constexpr uintptr_t kOffSliderStep                = 0x1E0; // float or uint32_t
constexpr uintptr_t kOffSliderFormatterVt         = 0x1E8; // CmuiFunc vtable
constexpr uintptr_t kOffSliderFormatterCap        = 0x1F0; // CmuiFunc capture
constexpr uintptr_t kOffSliderOnChangedVt         = 0x230; // CmuiFunc vtable
constexpr uintptr_t kOffSliderOnChangedCap        = 0x238; // CmuiFunc capture
constexpr uintptr_t kOffSliderValueElemId         = 0x278; // const char* ("value")

constexpr size_t    kTrackVtableSlotCount         = 21;
constexpr size_t    kSliderVtableSlotCount        = 22;
constexpr size_t    kInputMgrVtableSlotCount      = 32;

constexpr size_t    kVtableSlotInputDtor          = 0;
constexpr size_t    kVtableSlotInputJustPressed   = 1;
constexpr size_t    kVtableSlotInputHeld          = 2;
constexpr size_t    kVtableSlotInputActionAxis    = 4;
constexpr size_t    kVtableSlotInputMode          = 5;
constexpr size_t    kVtableSlotInputWheelUp       = 8;
constexpr size_t    kVtableSlotInputWheelDown     = 9;

constexpr size_t    kVtableSlotDtor               = 1;
constexpr size_t    kVtableSlotUpdate             = 14;
constexpr size_t    kVtableSlotRefreshDisplay     = 21;

constexpr int8_t    kMarginTop                    = 0;
constexpr int8_t    kMarginLeft                   = 2;

constexpr size_t    kMaxEditChars                 = 7;
constexpr double    kCaretBlinkHalfPeriodSec      = 0.53;

// Packed 0xAABBGGRR colours
constexpr uint32_t MakeRGBA(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    return (static_cast<uint32_t>(a) << 24) |
           (static_cast<uint32_t>(b) << 16) |
           (static_cast<uint32_t>(g) << 8)  |
           static_cast<uint32_t>(r);
}

constexpr uint32_t kColBoxBgFocused   = MakeRGBA(8,  10, 14, 140);
constexpr uint32_t kColBoxBgHover     = MakeRGBA(8,  10, 14, 175);
constexpr uint32_t kColBoxBgEditing   = MakeRGBA(8,  12, 20, 238);
constexpr uint32_t kColBorderFocused  = MakeRGBA(255, 255, 255,  45);
constexpr uint32_t kColBorderHover    = MakeRGBA(255, 255, 255, 130);
constexpr uint32_t kColBorderEditing  = MakeRGBA(24,  134, 232, 255);
constexpr uint32_t kColSelection      = MakeRGBA(24,  134, 232, 115);
constexpr uint32_t kColCaret          = MakeRGBA(245, 252, 255, 255);

struct CmuiFuncVtable {
    void* invoke;
    void* copy;
    void* move;
    void* destroy;
};

struct EngineUiString {
    char buf[16];
    uint64_t size;
    uint64_t cap;
};
static_assert(sizeof(EngineUiString) == 0x20, "EngineUiString must be 0x20 bytes");

struct HashedString {
    uint64_t hash;
    const char* str;
};
static_assert(sizeof(HashedString) == 0x10, "HashedString must be 0x10 bytes");

using FnGetRootElement      = void**(*)(void* obj, void** outPtr);
using FnFindChildById       = void*(*)(void* elem, const char* id);
using FnUiGetBool           = uint8_t(*)(void* elem);
using FnUiSetBool           = void(*)(void* elem, uint8_t val);
using FnUiSetFloat          = void(*)(void* elem, float val);
using FnUiSetMargin         = void(*)(void* elem, int8_t side, float val);
using FnInitTemplateRef     = void*(*)(uint64_t* outHash, const char* templateId);
using FnInitTemplateBuilder = void*(*)(void* builder, const uint64_t* tplHash);
using FnSetEngineString     = void(*)(void* engStr, const char* cstr);
using FnBuildTemplate       = void**(*)(void* builder, void** outUniquePtr);
using FnDestroyTemplateBldr = void(*)(void* builder);
using FnAttachChildElement  = void*(*)(void* parentElem, void** pUniqueElem);
using FnGetUiAllocator      = void*(*)();
using FnControlUpdate       = void(*)(void* control, float dt, void* inputCtx);
using FnControlDtor         = void*(*)(void* control, uint32_t flags);
using FnRefreshDisplay      = void(*)(void* sliderWidget);
using FnSetSliderValue      = void(*)(void* sliderWidget, float val);
using FnSliderSyncDisplay   = void(*)(void* sliderWidget);
using FnInputIsFocused      = uint8_t(*)(void* inputCtx, void* control);
using FnInputGetCursorNorm  = float*(*)(void* inputCtx, float* outNorm4);
using FnUiScreenNormToLocal = float*(*)(void* elem, float* outLocalNorm4, const float* cursorNorm4);
using FnFocusSetFocus       = void(*)(void* inputCtx, void* control);
using FnTextElemSetText     = void(*)(void* textElem, const char* text);
using FnFontGetScale        = float(*)(void* fontStyle);                        // vtable +0x20 (slot 4)
using FnFontGetTracking     = float(*)(void* fontStyle);                        // vtable +0x38 (slot 7)
using FnFontGetGlyph        = const void*(*)(void* fontStyle, uint32_t, uint32_t); // vtable +0x60 (slot 12)
using FnElemCS              = void(*)(void* cs);
using FnUiAllocFree         = void(*)(void* alloc, void* ptr);

using FnInputMgrDtor        = void*(*)(void* mgr, uint32_t flags);
using FnInputMgrActionBool  = uint8_t(*)(void* mgr, const HashedString* act);
using FnInputMgrActionFloat = float(*)(void* mgr, const HashedString* act);
using FnInputMgrMode        = uint8_t(*)(void* mgr);
using FnInputMgrWheel       = int32_t(*)(void* mgr);

struct SolidRect {
    void* wrapper = nullptr;
    void* rect = nullptr;
    float w = 0.0f;
    float h = 0.0f;
    uint32_t rgba = 0xFFFFFFFFu;
};

struct PendingTrackRecord {
    void* track = nullptr;
    void* slider = nullptr;
    void* origVtable = nullptr;
    void* clonedVtable[kTrackVtableSlotCount] = {};
};

struct SliderCalibration {
    bool valid = false;
    bool allowNegative = false;
    bool allowDecimal = false;
    int decimals = 0;
    double rawMin = 0.0;
    double rawMax = 0.0;
    double rawStep = 1.0;
    double dispA = 0.0;
    double rawA = 0.0;
    double dispPerRaw = 1.0;
    double dispMin = 0.0;
    double dispMax = 0.0;
};

struct SliderRecord {
    void* widget = nullptr;
    void* rowElem = nullptr;
    void* visualParent = nullptr;
    void* valueElem = nullptr;
    void* trackElem = nullptr;
    void* origVtable = nullptr;
    void* clonedVtable[kSliderVtableSlotCount] = {};
    bool isFloat = true;
    bool calibrated = false;
    SliderCalibration cal{};

    // Lazy inline visuals
    bool visualsAttempted = false;
    bool visualsReady = false;
    SolidRect bgRect{};
    SolidRect selRect{};
    SolidRect borderTop{};
    SolidRect borderBottom{};
    SolidRect borderLeft{};
    SolidRect borderRight{};
    SolidRect caretRect{};

    int8_t lastVisualState = -1; // -1=init, 0=hidden, 1=focused, 2=hover, 3=editing
    float lastBoxLeft = -1.0f;
    float lastBoxTop = -1.0f;
    float lastBoxW = -1.0f;
    float lastBoxH = -1.0f;
};

enum class KeyEvtKind {
    EnterActivate,
    Commit,
    Cancel,
    Backspace,
    Delete,
    MoveLeft,
    MoveRight,
    MoveHome,
    MoveEnd,
    SelectAll,
    Copy,
    Cut,
    Paste,
    InsertChar,
    FocusLost,
};

struct KeyEvent {
    KeyEvtKind kind = KeyEvtKind::Cancel;
    char ch = '\0';
    bool shift = false;
    bool ctrl = false;
};

struct ActiveEditState {
    bool active = false;
    SliderRecord* rec = nullptr;
    std::string text;
    std::string origDisplayText;
    double origRawVal = 0.0;
    size_t caretPos = 0;
    size_t selAnchor = 0;
    bool mouseSelecting = false;
    double blinkAccum = 0.0;
    bool caretVisible = true;
    bool waitReleaseOnOpen = false;
    float openDragStartX = 0.0f;
    size_t openDragAnchorPos = 0;
    ULONGLONG lastBoxClickTick = 0;
};

uintptr_t g_exeBase = 0;
bool g_initialized = false;

std::unordered_map<void*, PendingTrackRecord*> g_pendingTracks;
std::unordered_map<void*, SliderRecord*> g_sliders;
ActiveEditState g_edit;
SliderRecord* g_focusedSlider = nullptr;
SliderRecord* g_hoveredBoxSlider = nullptr;
int g_suppressInputFrames = 0;
void* g_lastRootElem = nullptr;

// IUIInputProvider hook state
void* g_hookedInputMgr = nullptr;
void* g_inputMgrOrigVt = nullptr;
void* g_inputMgrClonedVt[kInputMgrVtableSlotCount] = {};

// Win32 WndProc subclass state
HWND g_subclassedHwnd = nullptr;
WNDPROC g_origWndProc = nullptr;
std::atomic<bool> g_editActiveAtomic{false};
std::atomic<bool> g_anySliderFocusedAtomic{false};
std::atomic<ULONGLONG> g_focusedSliderTick{0};
std::atomic<bool> g_hoverBoxAtomic{false};
std::atomic<ULONGLONG> g_hoverBoxTick{0};
HCURSOR g_ibeamCursor = nullptr;
HCURSOR g_savedNormalCursor = nullptr;
bool g_cursorOverriddenByUs = false;
std::mutex g_keyMutex;
std::vector<KeyEvent> g_keyQueue;

// ---- SEH-safe POD helpers ----

bool SafeReadPtr(uintptr_t addr, void** outVal) {
    if (addr < 0x10000 || !outVal) return false;
    __try {
        *outVal = *reinterpret_cast<void* const*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadFloat(uintptr_t addr, float* outVal) {
    if (addr < 0x10000 || !outVal) return false;
    __try {
        *outVal = *reinterpret_cast<const float*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadUInt8(uintptr_t addr, uint8_t* outVal) {
    if (addr < 0x10000 || !outVal) return false;
    __try {
        *outVal = *reinterpret_cast<const uint8_t*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadUInt32(uintptr_t addr, uint32_t* outVal) {
    if (addr < 0x10000 || !outVal) return false;
    __try {
        *outVal = *reinterpret_cast<const uint32_t*>(addr);
        return true;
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

bool SafeWritePtr(uintptr_t addr, void* val) {
    if (addr < 0x10000) return false;
    __try {
        *reinterpret_cast<void**>(addr) = val;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeCloneVtable(void* origVt, void** dst, size_t count, size_t* outCopied = nullptr) {
    if (!origVt || !dst || count == 0) return false;
    size_t copied = 0;
    __try {
        auto* src = reinterpret_cast<void* const*>(origVt);
        for (size_t i = 0; i < count; ++i) {
            dst[i] = src[i];
            ++copied;
        }
        if (outCopied) *outCopied = copied;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (outCopied) *outCopied = copied;
        return copied > 0;
    }
}

bool SafeReadCStr(const char* ptr, char* outBuf, size_t outCap) {
    if (!ptr || !outBuf || outCap == 0) return false;
    outBuf[0] = '\0';
    __try {
        for (size_t i = 0; i + 1 < outCap; ++i) {
            char c = ptr[i];
            outBuf[i] = c;
            if (c == '\0') return true;
        }
        outBuf[outCap - 1] = '\0';
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outBuf[0] = '\0';
        return false;
    }
}

bool SafeReadEngineString(const void* engStrPtr, std::string& outStr) {
    outStr.clear();
    if (!engStrPtr) return false;
    __try {
        const auto* s = reinterpret_cast<const EngineUiString*>(engStrPtr);
        uint64_t len = s->size;
        uint64_t cap = s->cap;
        if (len > 512) return false;
        const char* src = (cap >= 16)
            ? *reinterpret_cast<const char* const*>(s->buf)
            : s->buf;
        if (!src) return false;
        outStr.assign(src, static_cast<size_t>(len));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outStr.clear();
        return false;
    }
}

void FreeEngineUiStringIfHeap(EngineUiString& s) {
    if (s.cap >= 16 && g_exeBase != 0) {
        void* heapPtr = nullptr;
        std::memcpy(&heapPtr, s.buf, sizeof(void*));
        if (heapPtr) {
            void* alloc = reinterpret_cast<FnGetUiAllocator>(g_exeBase + kRvaGetUiAllocator)();
            if (alloc) {
                void* allocVt = nullptr;
                if (SafeReadPtr(reinterpret_cast<uintptr_t>(alloc), &allocVt) && allocVt) {
                    void* freeFn = nullptr;
                    if (SafeReadPtr(reinterpret_cast<uintptr_t>(allocVt) + 2 * sizeof(void*), &freeFn) && freeFn) {
                        reinterpret_cast<FnUiAllocFree>(freeFn)(alloc, heapPtr);
                    }
                }
            }
        }
    }
    s.size = 0;
    s.cap = 15;
    s.buf[0] = '\0';
}

// ---- Native UIElement helpers ----

void* GetControlRootElement(void* control) {
    if (!control || g_exeBase == 0) return nullptr;
    uint64_t buf[8] = {};
    void** slot = reinterpret_cast<FnGetRootElement>(g_exeBase + kRvaGetRootElement)(
        control, reinterpret_cast<void**>(buf));
    return slot ? *slot : nullptr;
}

void* FindChildElement(void* parentElem, const char* id) {
    if (!parentElem || !id || !id[0] || g_exeBase == 0) return nullptr;
    return reinterpret_cast<FnFindChildById>(g_exeBase + kRvaFindChildById)(parentElem, id);
}

bool IsElemVisible(void* elem) {
    if (!elem || g_exeBase == 0) return false;
    return reinterpret_cast<FnUiGetBool>(g_exeBase + kRvaUiIsVisible)(elem) != 0;
}

bool IsElemEnabled(void* elem) {
    if (!elem || g_exeBase == 0) return false;
    return reinterpret_cast<FnUiGetBool>(g_exeBase + kRvaUiIsEnabled)(elem) != 0;
}

bool IsElemEffectivelyVisible(void* elem) {
    if (!elem || !IsElemVisible(elem)) return false;
    uint8_t eff = 0;
    return SafeReadUInt8(reinterpret_cast<uintptr_t>(elem) + kOffElemEffectiveVisible, &eff) && eff != 0;
}

void SetElemVisible(void* elem, bool vis) {
    if (!elem || g_exeBase == 0) return;
    reinterpret_cast<FnUiSetBool>(g_exeBase + kRvaUiSetVisible)(elem, vis ? 1 : 0);
}

void SetElemEnabled(void* elem, bool en) {
    if (!elem || g_exeBase == 0) return;
    reinterpret_cast<FnUiSetBool>(g_exeBase + kRvaUiSetEnabled)(elem, en ? 1 : 0);
}

void SetElemSize(void* elem, float w, float h) {
    if (!elem || g_exeBase == 0) return;
    reinterpret_cast<FnUiSetFloat>(g_exeBase + kRvaUiSetWidth)(elem, w);
    reinterpret_cast<FnUiSetFloat>(g_exeBase + kRvaUiSetHeight)(elem, h);
}

void SetElemPos(void* elem, float left, float top) {
    if (!elem || g_exeBase == 0) return;
    auto fnMargin = reinterpret_cast<FnUiSetMargin>(g_exeBase + kRvaUiSetMargin);
    fnMargin(elem, kMarginLeft, left);
    fnMargin(elem, kMarginTop, top);
}

void SetRectColour(void* rectElem, uint32_t rgba) {
    if (!rectElem) return;
    SafeWriteUInt32(reinterpret_cast<uintptr_t>(rectElem) + kOffRectColour, rgba);
    SafeWriteUInt8(reinterpret_cast<uintptr_t>(rectElem) + kOffElemVisualDirty, 1);
    if (g_exeBase != 0) {
        void* parent = nullptr;
        if (SafeReadPtr(reinterpret_cast<uintptr_t>(rectElem) + kOffElemParent, &parent) && parent) {
            reinterpret_cast<void(*)(void*)>(g_exeBase + kRvaUiMarkChildVisualDirty)(parent);
        }
    }
}

void SetTextElementText(void* textElem, const char* text) {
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
    builder[0x38] = 0; // halign = left
    builder[0x39] = 0; // valign = top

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
            void* found = FindFirstRectElement(*cur, depth + 1);
            if (found) return found;
        }
    }
    return nullptr;
}

bool EnsureSolidRectResolved(SolidRect& sr) {
    if (sr.rect) return true;
    if (!sr.wrapper) return false;
    sr.rect = FindFirstRectElement(sr.wrapper);
    if (sr.rect) {
        SetElemSize(sr.rect, sr.w, sr.h);
        SetRectColour(sr.rect, sr.rgba);
        return true;
    }
    return false;
}

SolidRect CreateSolidRect(void* parentElem, const char* id, float left, float top, float w, float h, uint32_t rgba) {
    SolidRect sr{};
    sr.w = w;
    sr.h = h;
    sr.rgba = rgba;
    sr.wrapper = InstantiateTemplateInto(parentElem, "season_reward_level_pill", id);
    if (!sr.wrapper) return sr;
    SetElemPos(sr.wrapper, left, top);
    SetElemSize(sr.wrapper, w, h);
    EnsureSolidRectResolved(sr);
    SetElemVisible(sr.wrapper, false);
    SetElemEnabled(sr.wrapper, false);
    if (sr.rect && sr.rect != sr.wrapper) {
        SetElemVisible(sr.rect, false);
        SetElemEnabled(sr.rect, false);
    }
    return sr;
}

void SetSolidRectVisible(SolidRect& sr, bool vis) {
    EnsureSolidRectResolved(sr);
    if (sr.wrapper) SetElemVisible(sr.wrapper, vis);
    if (sr.rect && sr.rect != sr.wrapper) SetElemVisible(sr.rect, vis);
}

void SetSolidRectPos(SolidRect& sr, float left, float top) {
    EnsureSolidRectResolved(sr);
    if (sr.wrapper) SetElemPos(sr.wrapper, left, top);
}

void SetSolidRectSize(SolidRect& sr, float w, float h) {
    sr.w = w;
    sr.h = h;
    EnsureSolidRectResolved(sr);
    if (sr.wrapper) SetElemSize(sr.wrapper, w, h);
    if (sr.rect && sr.rect != sr.wrapper) SetElemSize(sr.rect, w, h);
}

void SetSolidRectColour(SolidRect& sr, uint32_t rgba) {
    sr.rgba = rgba;
    EnsureSolidRectResolved(sr);
    if (sr.rect) SetRectColour(sr.rect, rgba);
}

void MoveChildBeforeSibling(void* parentElem, void* childToMove, void* targetSibling) {
    if (!parentElem || !childToMove || !targetSibling || childToMove == targetSibling || g_exeBase == 0) {
        return;
    }
    auto fnLock   = reinterpret_cast<FnElemCS>(g_exeBase + kRvaElemLockCS);
    auto fnUnlock = reinterpret_cast<FnElemCS>(g_exeBase + kRvaElemUnlockCS);
    void* cs = reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(parentElem) + kOffElemCritSec);

    bool moved = false;
    fnLock(cs);
    __try {
        void* beginPtr = *reinterpret_cast<void* const*>(reinterpret_cast<uintptr_t>(parentElem) + kOffElemChildrenBegin);
        void* endPtr   = *reinterpret_cast<void* const*>(reinterpret_cast<uintptr_t>(parentElem) + kOffElemChildrenEnd);
        if (beginPtr && endPtr && endPtr > beginPtr) {
            auto** arr = reinterpret_cast<void**>(beginPtr);
            ptrdiff_t count = reinterpret_cast<void**>(endPtr) - arr;
            ptrdiff_t childIdx = -1;
            ptrdiff_t targetIdx = -1;
            for (ptrdiff_t i = 0; i < count; ++i) {
                if (arr[i] == childToMove) childIdx = i;
                if (arr[i] == targetSibling) targetIdx = i;
            }
            if (childIdx > targetIdx && targetIdx >= 0) {
                for (ptrdiff_t i = childIdx; i > targetIdx; --i) {
                    arr[i] = arr[i - 1];
                }
                arr[targetIdx] = childToMove;
                moved = true;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    fnUnlock(cs);
    if (moved) {
        reinterpret_cast<void(*)(void*)>(g_exeBase + kRvaUiMarkChildVisualDirty)(parentElem);
    }
}

bool ReadElemScreenRect(void* elem, float* outX, float* outY, float* outW, float* outH) {
    if (!elem) return false;
    uintptr_t base = reinterpret_cast<uintptr_t>(elem) + kOffElemScreenRect;
    return SafeReadFloat(base + 0,  outX) &&
           SafeReadFloat(base + 4,  outY) &&
           SafeReadFloat(base + 8,  outW) &&
           SafeReadFloat(base + 12, outH);
}

void* FindScreenRootAncestor(void* elem) {
    void* cur = elem;
    for (int i = 0; i < 24 && cur; ++i) {
        void* parent = nullptr;
        if (!SafeReadPtr(reinterpret_cast<uintptr_t>(cur) + kOffElemParent, &parent) || !parent) {
            return cur;
        }
        cur = parent;
    }
    return cur;
}

bool SafeScreenNormToLocal(void* elem, float outLocalNorm[4], const float cursorNorm[4]) {
    if (!elem || !outLocalNorm || !cursorNorm || g_exeBase == 0) return false;
    __try {
        reinterpret_cast<FnUiScreenNormToLocal>(g_exeBase + kRvaUiScreenNormToLocal)(
            elem, outLocalNorm, cursorNorm);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool GetCursorNorm(void* inputCtx, float outNorm[4]) {
    if (!inputCtx || !outNorm || g_exeBase == 0) return false;
    float* res = nullptr;
    __try {
        res = reinterpret_cast<FnInputGetCursorNorm>(g_exeBase + kRvaInputGetCursorNorm)(inputCtx, outNorm);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        res = nullptr;
    }
    return res != nullptr && std::isfinite(outNorm[0]) && std::isfinite(outNorm[1]);
}

bool GetCursorLocalPosForElem(const float cursorNorm[4], void* elem, float* outLocalX, float* outLocalY) {
    if (!cursorNorm || !elem || !outLocalX || !outLocalY || g_exeBase == 0) return false;

    uint8_t hasTransform = 0;
    if (!SafeReadUInt8(reinterpret_cast<uintptr_t>(elem) + kOffElemHasTransform, &hasTransform) ||
        (hasTransform & 1) == 0) {
        return false;
    }

    void* rootElem = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(elem) + kOffElemRoot, &rootElem) || !rootElem) {
        rootElem = FindScreenRootAncestor(elem);
    }
    if (!rootElem) rootElem = g_lastRootElem;
    if (!rootElem) return false;
    g_lastRootElem = rootElem;

    float rootX = 0.0f, rootY = 0.0f, rootW = 1920.0f, rootH = 1080.0f;
    if (!ReadElemScreenRect(rootElem, &rootX, &rootY, &rootW, &rootH) ||
        rootW <= 10.0f || rootH <= 10.0f) {
        return false;
    }

    alignas(16) float localNorm[4] = {};
    if (!SafeScreenNormToLocal(elem, localNorm, cursorNorm) ||
        !std::isfinite(localNorm[0]) || !std::isfinite(localNorm[1])) {
        return false;
    }

    *outLocalX = localNorm[0] * rootW;
    *outLocalY = localNorm[1] * rootH;
    return true;
}

bool IsCursorInsideAncestorScissors(const float cursorNorm[4], void* elem) {
    if (!cursorNorm || !elem) return false;
    void* cur = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(elem) + kOffElemParent, &cur)) {
        return true;
    }
    for (int i = 0; i < 24 && cur; ++i) {
        uint32_t scissorMode = 0;
        if (SafeReadUInt32(reinterpret_cast<uintptr_t>(cur) + kOffElemScissorMode, &scissorMode) &&
            scissorMode == 1) {
            float ax = 0.0f, ay = 0.0f, aw = 0.0f, ah = 0.0f;
            if (ReadElemScreenRect(cur, &ax, &ay, &aw, &ah) && aw > 0.0f && ah > 0.0f) {
                float lx = 0.0f, ly = 0.0f;
                if (GetCursorLocalPosForElem(cursorNorm, cur, &lx, &ly)) {
                    if (lx < 0.0f || lx > aw || ly < 0.0f || ly > ah) {
                        return false;
                    }
                }
            }
        }
        void* nextParent = nullptr;
        if (!SafeReadPtr(reinterpret_cast<uintptr_t>(cur) + kOffElemParent, &nextParent)) {
            break;
        }
        cur = nextParent;
    }
    return true;
}

// ---- Universal formatter calibration & value application ----

bool CallSliderFormatter(SliderRecord* rec, double rawVal, std::string& outStr) {
    outStr.clear();
    if (!rec || !rec->widget || g_exeBase == 0) return false;

    uintptr_t w = reinterpret_cast<uintptr_t>(rec->widget);
    void* fmtVtPtr = nullptr;
    if (!SafeReadPtr(w + kOffSliderFormatterVt, &fmtVtPtr) || !fmtVtPtr) return false;

    uintptr_t vtAddr = reinterpret_cast<uintptr_t>(fmtVtPtr);
    if (vtAddr == g_exeBase + kRvaEmptyFloatFormatterVTable ||
        vtAddr == g_exeBase + kRvaEmptyUintFormatterVTable) {
        char buf[32] = {};
        if (rec->isFloat) {
            std::snprintf(buf, sizeof(buf), "%.2g", rawVal);
        } else {
            long long iv = std::llround(rawVal);
            if (iv < 0) iv = 0;
            std::snprintf(buf, sizeof(buf), "%lld", iv);
        }
        outStr = buf;
        return true;
    }

    auto* vt = reinterpret_cast<CmuiFuncVtable*>(fmtVtPtr);
    void* invokeFn = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(&vt->invoke), &invokeFn) || !invokeFn) {
        return false;
    }
    void* capture = reinterpret_cast<void*>(w + kOffSliderFormatterCap);

    EngineUiString engStr{};
    engStr.size = 0;
    engStr.cap = 15;
    engStr.buf[0] = '\0';

    if (rec->isFloat) {
        float arg = static_cast<float>(rawVal);
        using FnFmtFloat = EngineUiString*(*)(EngineUiString*, void*, const float*);
        reinterpret_cast<FnFmtFloat>(invokeFn)(&engStr, capture, &arg);
    } else {
        long long iv = std::llround(rawVal);
        if (iv < 0) iv = 0;
        uint32_t arg = static_cast<uint32_t>(iv);
        using FnFmtUint = EngineUiString*(*)(EngineUiString*, void*, const uint32_t*);
        reinterpret_cast<FnFmtUint>(invokeFn)(&engStr, capture, &arg);
    }

    bool ok = SafeReadEngineString(&engStr, outStr);
    FreeEngineUiStringIfHeap(engStr);
    return ok && !outStr.empty();
}

bool ParseFirstNumber(const std::string& s, double* outNum, int* outDecimals) {
    if (!outNum || !outDecimals) return false;
    const size_t n = s.size();
    for (size_t i = 0; i < n; ++i) {
        char c = s[i];
        bool negStart = (c == '-' && i + 1 < n && (s[i + 1] >= '0' && s[i + 1] <= '9'));
        bool digitStart = (c >= '0' && c <= '9');
        if (!negStart && !digitStart) continue;

        size_t j = negStart ? (i + 1) : i;
        bool seenDot = false;
        int decimals = 0;
        while (j < n) {
            char d = s[j];
            if (d >= '0' && d <= '9') {
                if (seenDot) ++decimals;
                ++j;
            } else if (d == '.' && !seenDot && j + 1 < n && (s[j + 1] >= '0' && s[j + 1] <= '9')) {
                seenDot = true;
                ++j;
            } else {
                break;
            }
        }

        std::string sub = s.substr(i, j - i);
        char* endPtr = nullptr;
        double val = std::strtod(sub.c_str(), &endPtr);
        if (endPtr && endPtr != sub.c_str() && std::isfinite(val)) {
            *outNum = val;
            *outDecimals = decimals;
            return true;
        }
        i = j;
    }
    return false;
}

bool ReadSliderRawBounds(SliderRecord* rec, double* outCur, double* outMin, double* outMax, double* outStep) {
    if (!rec || !rec->widget) return false;
    uintptr_t w = reinterpret_cast<uintptr_t>(rec->widget);
    if (rec->isFloat) {
        float c = 0.0f, mn = 0.0f, mx = 0.0f, st = 0.0f;
        if (!SafeReadFloat(w + kOffSliderCurVal, &c) ||
            !SafeReadFloat(w + kOffSliderMinVal, &mn) ||
            !SafeReadFloat(w + kOffSliderMaxVal, &mx) ||
            !SafeReadFloat(w + kOffSliderStep,   &st)) {
            return false;
        }
        *outCur = c;
        *outMin = mn;
        *outMax = mx;
        *outStep = st;
        return mx > mn;
    } else {
        uint32_t c = 0, mn = 0, mx = 0, st = 0;
        if (!SafeReadUInt32(w + kOffSliderCurVal, &c) ||
            !SafeReadUInt32(w + kOffSliderMinVal, &mn) ||
            !SafeReadUInt32(w + kOffSliderMaxVal, &mx) ||
            !SafeReadUInt32(w + kOffSliderStep,   &st)) {
            return false;
        }
        *outCur = static_cast<double>(c);
        *outMin = static_cast<double>(mn);
        *outMax = static_cast<double>(mx);
        *outStep = static_cast<double>(st);
        return mx > mn;
    }
}

bool CalibrateSlider(SliderRecord* rec, SliderCalibration& outCal) {
    outCal = {};
    double cur = 0.0, mn = 0.0, mx = 0.0, st = 0.0;
    if (!ReadSliderRawBounds(rec, &cur, &mn, &mx, &st)) {
        return false;
    }

    double mid = (mn + mx) * 0.5;
    double stepPt = mn + (st > 0.0 ? st : (mx - mn) * 0.1);
    if (!rec->isFloat) {
        mid = std::floor(mid);
        stepPt = std::round(stepPt);
    }
    stepPt = std::clamp(stepPt, mn, mx);

    struct Sample {
        double raw;
        bool ok;
        double disp;
        int dec;
    };
    Sample samples[4] = {
        { mn,     false, 0.0, 0 },
        { mx,     false, 0.0, 0 },
        { mid,    false, 0.0, 0 },
        { stepPt, false, 0.0, 0 },
    };

    int maxDec = 0;
    std::string fmtOut;
    for (auto& s : samples) {
        if (CallSliderFormatter(rec, s.raw, fmtOut) && ParseFirstNumber(fmtOut, &s.disp, &s.dec)) {
            s.ok = true;
            if (s.dec > maxDec) maxDec = s.dec;
        }
    }

    // Prefer (min, max); fallback to (mid, max), (min+step, max), (min, mid)
    constexpr int kPairs[4][2] = { {0, 1}, {2, 1}, {3, 1}, {0, 2} };
    int idxA = -1, idxB = -1;
    for (const auto& p : kPairs) {
        const Sample& a = samples[p[0]];
        const Sample& b = samples[p[1]];
        if (a.ok && b.ok && std::fabs(b.raw - a.raw) > 1e-6 && std::fabs(b.disp - a.disp) > 1e-5) {
            idxA = p[0];
            idxB = p[1];
            break;
        }
    }
    if (idxA < 0 || idxB < 0) {
        return false;
    }

    const Sample& a = samples[idxA];
    const Sample& b = samples[idxB];
    double dispPerRaw = (b.disp - a.disp) / (b.raw - a.raw);
    if (!std::isfinite(dispPerRaw) || std::fabs(dispPerRaw) < 1e-7) {
        return false;
    }

    double dispMin = a.disp + (mn - a.raw) * dispPerRaw;
    double dispMax = a.disp + (mx - a.raw) * dispPerRaw;
    double dispStep = std::fabs(st * dispPerRaw);
    double dispStepFrac = std::fabs(dispStep - std::round(dispStep));

    outCal.valid = true;
    outCal.rawMin = mn;
    outCal.rawMax = mx;
    outCal.rawStep = st;
    outCal.dispA = a.disp;
    outCal.rawA = a.raw;
    outCal.dispPerRaw = dispPerRaw;
    outCal.dispMin = std::min(dispMin, dispMax);
    outCal.dispMax = std::max(dispMin, dispMax);
    outCal.allowNegative = (outCal.dispMin < -1e-4);
    outCal.allowDecimal = (maxDec > 0) || (dispStepFrac > 1e-3 && dispStepFrac < 0.999);
    outCal.decimals = std::clamp(maxDec, 0, 3);
    if (outCal.allowDecimal && outCal.decimals == 0) {
        outCal.decimals = 1;
    }
    return true;
}

bool EnsureSliderCalibrated(SliderRecord* rec) {
    if (!rec) return false;
    if (!rec->calibrated) {
        rec->calibrated = true;
        CalibrateSlider(rec, rec->cal);
    }
    return rec->cal.valid;
}

void ApplySliderRawValue(SliderRecord* rec, double rawVal) {
    if (!rec || !rec->widget || g_exeBase == 0) return;
    double cur = 0.0, mn = 0.0, mx = 0.0, st = 0.0;
    if (!ReadSliderRawBounds(rec, &cur, &mn, &mx, &st)) return;

    double clamped = std::clamp(rawVal, mn, mx);
    if (rec->isFloat) {
        reinterpret_cast<FnSetSliderValue>(g_exeBase + kRvaSetSliderValue)(
            rec->widget, static_cast<float>(clamped));
    } else {
        long long iv = std::llround(clamped);
        uint32_t uMin = static_cast<uint32_t>(mn);
        uint32_t uMax = static_cast<uint32_t>(mx);
        uint32_t uVal = static_cast<uint32_t>(std::clamp<long long>(iv, uMin, uMax));

        uintptr_t w = reinterpret_cast<uintptr_t>(rec->widget);
        SafeWriteUInt32(w + kOffSliderCurVal, uVal);

        void* cbVtPtr = nullptr;
        if (SafeReadPtr(w + kOffSliderOnChangedVt, &cbVtPtr) && cbVtPtr &&
            reinterpret_cast<uintptr_t>(cbVtPtr) != (g_exeBase + kRvaEmptyUintOnChangeVTable)) {
            void* invokeFn = nullptr;
            if (SafeReadPtr(reinterpret_cast<uintptr_t>(cbVtPtr), &invokeFn) && invokeFn) {
                using FnOnChanged = void(*)(void* capture, const uint32_t* pVal);
                reinterpret_cast<FnOnChanged>(invokeFn)(
                    reinterpret_cast<void*>(w + kOffSliderOnChangedCap), &uVal);
            }
        }
        reinterpret_cast<FnSliderSyncDisplay>(g_exeBase + kRvaSliderSyncTrackAndDisplay)(rec->widget);
    }
}

std::string FormatDisplayNumberForEdit(const SliderCalibration& cal, double dispVal) {
    char buf[32] = {};
    if (!cal.allowDecimal || cal.decimals <= 0) {
        long long iv = std::llround(dispVal);
        std::snprintf(buf, sizeof(buf), "%lld", iv);
    } else {
        char fmt[16] = {};
        std::snprintf(fmt, sizeof(fmt), "%%.%df", cal.decimals);
        double eps = 0.5 * std::pow(10.0, -cal.decimals);
        if (std::fabs(dispVal) < eps) dispVal = 0.0;
        std::snprintf(buf, sizeof(buf), fmt, dispVal);
    }
    std::string res(buf);
    if (res.size() > kMaxEditChars) {
        res.resize(kMaxEditChars);
    }
    return res;
}

// ---- Live IFontStyle & roboto_cnd_msdf 22px glyph metrics ----

float MeasureCharWidthFallback(char c, bool isTrackingMinus1) {
    // 22 / 56 = 0.392857f (roboto_cnd_msdf base=56 at size=22)
    constexpr float kScale = 22.0f / 56.0f;
    float baseAdv = 28.0f;
    if (c >= '0' && c <= '9') baseAdv = 28.0f;
    else if (c == '.') baseAdv = 15.0f;
    else if (c == '-') baseAdv = 14.0f;
    else if (c == '%') baseAdv = 36.0f;
    else if (c == ' ') baseAdv = 13.0f;
    return baseAdv * kScale + (isTrackingMinus1 ? -1.0f : 1.0f);
}

struct FontGlyphQuery {
    float xoffset = 0.0f;
    float yoffset = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
    float xadvance = 0.0f;
    bool ok = false;
};

bool TryQueryFontStyle(void* valueElem,
                       float* outScale,
                       float* outTracking,
                       void** outFontStyle,
                       FnFontGetGlyph* outGetGlyph) {
    if (!valueElem || !outScale || !outTracking || !outFontStyle || !outGetGlyph) return false;

    void* fontStyle = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(valueElem) + kOffTextElemFontStyle, &fontStyle) || !fontStyle) {
        return false;
    }

    void* vtPtr = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(fontStyle), &vtPtr) || !vtPtr) {
        return false;
    }

    void* fnScalePtr = nullptr;
    void* fnTrackPtr = nullptr;
    void* fnGlyphPtr = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(vtPtr) + 0x20, &fnScalePtr) || !fnScalePtr ||
        !SafeReadPtr(reinterpret_cast<uintptr_t>(vtPtr) + 0x38, &fnTrackPtr) || !fnTrackPtr ||
        !SafeReadPtr(reinterpret_cast<uintptr_t>(vtPtr) + 0x60, &fnGlyphPtr) || !fnGlyphPtr) {
        return false;
    }

    float scale = 0.0f;
    float tracking = 0.0f;
    bool callOk = false;
    __try {
        scale = reinterpret_cast<FnFontGetScale>(fnScalePtr)(fontStyle);
        tracking = reinterpret_cast<FnFontGetTracking>(fnTrackPtr)(fontStyle);
        callOk = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        callOk = false;
    }

    if (!callOk ||
        !std::isfinite(scale) || scale <= 0.05f || scale >= 5.0f ||
        !std::isfinite(tracking) || std::fabs(tracking) >= 20.0f) {
        return false;
    }

    *outScale = scale;
    *outTracking = tracking;
    *outFontStyle = fontStyle;
    *outGetGlyph = reinterpret_cast<FnFontGetGlyph>(fnGlyphPtr);
    return true;
}

bool QueryGlyphMetrics(void* fontStyle, FnFontGetGlyph fnGetGlyph, uint32_t cp, FontGlyphQuery& out) {
    out = {};
    if (!fontStyle || !fnGetGlyph) return false;

    const void* glyphPtr = nullptr;
    __try {
        glyphPtr = fnGetGlyph(fontStyle, cp, cp);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        glyphPtr = nullptr;
    }
    if (!glyphPtr) return false;

    uintptr_t gAddr = reinterpret_cast<uintptr_t>(glyphPtr);
    if (!SafeReadFloat(gAddr + kOffGlyphXOffset,  &out.xoffset) ||
        !SafeReadFloat(gAddr + kOffGlyphYOffset,  &out.yoffset) ||
        !SafeReadFloat(gAddr + kOffGlyphWidth,    &out.width) ||
        !SafeReadFloat(gAddr + kOffGlyphHeight,   &out.height) ||
        !SafeReadFloat(gAddr + kOffGlyphXAdvance, &out.xadvance)) {
        out = {};
        return false;
    }

    if (!std::isfinite(out.xoffset) || !std::isfinite(out.yoffset) ||
        !std::isfinite(out.width) || !std::isfinite(out.height) ||
        !std::isfinite(out.xadvance)) {
        out = {};
        return false;
    }

    out.ok = true;
    return true;
}

struct TextLayoutMetrics {
    float inkTop = 5.0f;
    float inkBottom = 22.0f;
    float caretX = 0.0f;
    float selLeft = 0.0f;
    float selRight = 0.0f;
    bool hasSelBounds = false;
};

void ComputeTextLayout(void* valueElem,
                       const std::string& text,
                       size_t caretPos,
                       size_t selStart,
                       size_t selEnd,
                       bool trackingMinus1,
                       TextLayoutMetrics& out) {
    out = {};
    float fontScale = 22.0f / 56.0f;
    float tracking = trackingMinus1 ? -1.0f : 1.0f;
    void* fontStyle = nullptr;
    FnFontGetGlyph fnGetGlyph = nullptr;
    bool hasLiveFont = TryQueryFontStyle(valueElem, &fontScale, &tracking, &fontStyle, &fnGetGlyph);

    if (hasLiveFont) {
        FontGlyphQuery zeroGlyph{};
        if (QueryGlyphMetrics(fontStyle, fnGetGlyph, static_cast<uint32_t>('0'), zeroGlyph) && zeroGlyph.height > 1.0f) {
            float padRaw = (zeroGlyph.height > 8.0f) ? 4.0f : 0.0f;
            out.inkTop = (zeroGlyph.yoffset + padRaw) * fontScale;
            out.inkBottom = (zeroGlyph.yoffset + zeroGlyph.height - padRaw) * fontScale;
        }
    }

    if (text.empty()) {
        out.caretX = 0.0f;
        return;
    }

    constexpr size_t kMaxLayoutGlyphs = 16;
    float glyphInkL[kMaxLayoutGlyphs] = {};
    float glyphInkR[kMaxLayoutGlyphs] = {};
    size_t n = std::min(text.size(), kMaxLayoutGlyphs);

    float penX = 0.0f;
    float maxInkRight = 0.0f;
    bool hasInk = false;
    for (size_t i = 0; i < n; ++i) {
        char c = text[i];
        float adv = 0.0f;
        float gL = penX + 0.5f;
        float gR = penX;

        FontGlyphQuery gq{};
        if (hasLiveFont && QueryGlyphMetrics(fontStyle, fnGetGlyph, static_cast<uint32_t>(static_cast<unsigned char>(c)), gq)) {
            float padRaw = (gq.width > 8.0f) ? 4.0f : 0.0f;
            gL = penX + (gq.xoffset + padRaw) * fontScale;
            gR = penX + (gq.xoffset + gq.width - padRaw) * fontScale;
            if (gR < gL) std::swap(gL, gR);
            adv = gq.xadvance * fontScale + tracking;
        } else {
            adv = MeasureCharWidthFallback(c, trackingMinus1);
            gR = penX + std::max(2.0f, adv - 1.0f);
        }

        glyphInkL[i] = gL;
        glyphInkR[i] = gR;
        if (!hasInk) {
            maxInkRight = gR;
            hasInk = true;
        } else {
            maxInkRight = std::max(maxInkRight, gR);
        }
        penX += adv;
    }

    size_t clampedCaret = std::min(caretPos, n);
    if (clampedCaret == 0) {
        out.caretX = std::max(-0.5f, glyphInkL[0] - 1.5f);
    } else if (clampedCaret >= n) {
        out.caretX = std::max(penX, maxInkRight + 1.0f);
    } else {
        out.caretX = (glyphInkR[clampedCaret - 1] + glyphInkL[clampedCaret]) * 0.5f;
    }

    size_t s0 = std::min(selStart, n);
    size_t s1 = std::min(selEnd, n);
    if (s0 < s1) {
        out.selLeft = (s0 == 0) ? (glyphInkL[0] - 1.5f) : ((glyphInkR[s0 - 1] + glyphInkL[s0]) * 0.5f);
        out.selRight = (s1 >= n) ? (glyphInkR[n - 1] + 1.5f) : ((glyphInkR[s1 - 1] + glyphInkL[s1]) * 0.5f);
        out.hasSelBounds = true;
    }
}

size_t FindNearestCaretPos(void* valueElem, const std::string& text, float relX, bool isTrackingMinus1) {
    if (relX <= 0.0f || text.empty()) return 0;

    float fontScale = 22.0f / 56.0f;
    float tracking = isTrackingMinus1 ? -1.0f : 1.0f;
    void* fontStyle = nullptr;
    FnFontGetGlyph fnGetGlyph = nullptr;
    bool hasLiveFont = TryQueryFontStyle(valueElem, &fontScale, &tracking, &fontStyle, &fnGetGlyph);

    float penX = 0.0f;
    for (size_t i = 0; i < text.size(); ++i) {
        char c = text[i];
        float adv = 0.0f;
        float gL = penX + 0.5f;
        float gR = penX;

        FontGlyphQuery gq{};
        if (hasLiveFont && QueryGlyphMetrics(fontStyle, fnGetGlyph, static_cast<uint32_t>(static_cast<unsigned char>(c)), gq)) {
            float padRaw = (gq.width > 8.0f) ? 4.0f : 0.0f;
            gL = penX + (gq.xoffset + padRaw) * fontScale;
            gR = penX + (gq.xoffset + gq.width - padRaw) * fontScale;
            if (gR < gL) std::swap(gL, gR);
            adv = gq.xadvance * fontScale + tracking;
        } else {
            adv = MeasureCharWidthFallback(c, isTrackingMinus1);
            gR = penX + std::max(2.0f, adv - 1.0f);
        }

        if (relX < (gL + gR) * 0.5f) {
            return i;
        }
        penX += adv;
    }
    return text.size();
}

// ---- Inline box geometry & visuals ----

struct BoxGeometry {
    bool valid = false;
    float valLocalX = 560.0f;
    float valLocalY = 11.0f;
    float boxLeft = 552.0f;
    float boxTop = 7.0f;
    float boxW = 68.0f;
    float boxH = 34.0f;
    bool trackingMinus1 = true;
};

bool ComputeBoxGeometry(SliderRecord* rec, BoxGeometry& out) {
    out = {};
    void* container = rec ? (rec->visualParent ? rec->visualParent : rec->rowElem) : nullptr;
    if (!rec || !container || !rec->valueElem) return false;

    float rx = 0.0f, ry = 0.0f, rw = 0.0f, rh = 0.0f;
    float vx = 0.0f, vy = 0.0f, vw = 0.0f, vh = 0.0f;
    if (!ReadElemScreenRect(container, &rx, &ry, &rw, &rh) || rw < 10.0f || rh < 10.0f) {
        return false;
    }
    if (!ReadElemScreenRect(rec->valueElem, &vx, &vy, &vw, &vh)) {
        return false;
    }

    float valLocalX = vx - rx;
    float valLocalY = vy - ry;
    if (valLocalX < 100.0f || valLocalX > 950.0f) {
        valLocalX = 560.0f;
    }
    if (valLocalY < 0.0f || valLocalY > 40.0f) {
        valLocalY = 11.0f;
    }

    float trackLocalX = valLocalX + 65.0f;
    if (rec->trackElem) {
        float tx = 0.0f, ty = 0.0f, tw = 0.0f, th = 0.0f;
        if (ReadElemScreenRect(rec->trackElem, &tx, &ty, &tw, &th) && tx > rx + 100.0f) {
            trackLocalX = tx - rx;
        }
    }

    float boxLeft = valLocalX - 8.0f;
    float boxRight = (trackLocalX > valLocalX + 30.0f) ? (trackLocalX - 5.0f) : (valLocalX + 64.0f);
    float boxW = std::clamp(boxRight - boxLeft, 52.0f, 84.0f);

    out.valid = true;
    out.valLocalX = valLocalX;
    out.valLocalY = valLocalY;
    out.boxLeft = boxLeft;
    out.boxTop = 7.0f;
    out.boxW = boxW;
    out.boxH = 34.0f;
    // smart_slider uses x=560 & roboto_22_t-1; input_device_smart_slider uses x=572 & roboto_22
    out.trackingMinus1 = (valLocalX < 570.0f);
    return true;
}

bool EnsureSliderVisualsCreated(SliderRecord* rec, const BoxGeometry& g) {
    if (!rec) return false;
    if (rec->visualsReady) return true;
    void* parent = rec->visualParent ? rec->visualParent : rec->rowElem;
    if (rec->visualsAttempted || !parent || !rec->valueElem) return false;
    rec->visualsAttempted = true;

    rec->bgRect  = CreateSolidRect(parent, "glmod_sl_bg",  g.boxLeft, g.boxTop, g.boxW, g.boxH, kColBoxBgFocused);
    rec->selRect = CreateSolidRect(parent, "glmod_sl_sel", g.valLocalX - 1.0f, g.valLocalY + 2.0f, 10.0f, 22.0f, kColSelection);

    // Ensure bgRect and selRect render UNDER valueElem
    if (rec->bgRect.wrapper) {
        MoveChildBeforeSibling(parent, rec->bgRect.wrapper, rec->valueElem);
    }
    if (rec->selRect.wrapper) {
        MoveChildBeforeSibling(parent, rec->selRect.wrapper, rec->valueElem);
    }

    rec->borderTop    = CreateSolidRect(parent, "glmod_sl_bt", g.boxLeft, g.boxTop, g.boxW, 1.0f, kColBorderFocused);
    rec->borderBottom = CreateSolidRect(parent, "glmod_sl_bb", g.boxLeft, g.boxTop + g.boxH - 1.0f, g.boxW, 1.0f, kColBorderFocused);
    rec->borderLeft   = CreateSolidRect(parent, "glmod_sl_bl", g.boxLeft, g.boxTop, 1.0f, g.boxH, kColBorderFocused);
    rec->borderRight  = CreateSolidRect(parent, "glmod_sl_br", g.boxLeft + g.boxW - 1.0f, g.boxTop, 1.0f, g.boxH, kColBorderFocused);
    rec->caretRect    = CreateSolidRect(parent, "glmod_sl_cr", g.valLocalX, g.valLocalY + 3.0f, 2.0f, 20.0f, kColCaret);

    rec->visualsReady = (rec->bgRect.wrapper != nullptr && rec->borderTop.wrapper != nullptr && rec->caretRect.wrapper != nullptr);
    return rec->visualsReady;
}

void HideSliderVisuals(SliderRecord* rec) {
    if (!rec || !rec->visualsReady || rec->lastVisualState == 0) return;
    rec->lastVisualState = 0;
    SetSolidRectVisible(rec->bgRect, false);
    SetSolidRectVisible(rec->selRect, false);
    SetSolidRectVisible(rec->borderTop, false);
    SetSolidRectVisible(rec->borderBottom, false);
    SetSolidRectVisible(rec->borderLeft, false);
    SetSolidRectVisible(rec->borderRight, false);
    SetSolidRectVisible(rec->caretRect, false);
}

void SyncSliderVisuals(SliderRecord* rec, const BoxGeometry& g, int8_t state) {
    if (!rec || !g.valid) return;
    if (state == 0 && !rec->visualsReady) return;
    if (state != 0 && !EnsureSliderVisualsCreated(rec, g)) return;
    if (state == 0) {
        HideSliderVisuals(rec);
        return;
    }

    bool geomChanged = (std::fabs(g.boxLeft - rec->lastBoxLeft) > 0.25f ||
                        std::fabs(g.boxTop  - rec->lastBoxTop)  > 0.25f ||
                        std::fabs(g.boxW    - rec->lastBoxW)    > 0.25f ||
                        std::fabs(g.boxH    - rec->lastBoxH)    > 0.25f);
    bool stateChanged = (state != rec->lastVisualState);

    float thickness = (state == 3) ? 2.0f : 1.0f;
    if (geomChanged || stateChanged) {
        rec->lastBoxLeft = g.boxLeft;
        rec->lastBoxTop  = g.boxTop;
        rec->lastBoxW    = g.boxW;
        rec->lastBoxH    = g.boxH;

        SetSolidRectPos(rec->bgRect, g.boxLeft, g.boxTop);
        SetSolidRectSize(rec->bgRect, g.boxW, g.boxH);

        SetSolidRectPos(rec->borderTop, g.boxLeft, g.boxTop);
        SetSolidRectSize(rec->borderTop, g.boxW, thickness);

        SetSolidRectPos(rec->borderBottom, g.boxLeft, g.boxTop + g.boxH - thickness);
        SetSolidRectSize(rec->borderBottom, g.boxW, thickness);

        SetSolidRectPos(rec->borderLeft, g.boxLeft, g.boxTop);
        SetSolidRectSize(rec->borderLeft, thickness, g.boxH);

        SetSolidRectPos(rec->borderRight, g.boxLeft + g.boxW - thickness, g.boxTop);
        SetSolidRectSize(rec->borderRight, thickness, g.boxH);
    }

    if (stateChanged) {
        rec->lastVisualState = state;
        uint32_t bgCol = (state == 3) ? kColBoxBgEditing : (state == 2 ? kColBoxBgHover : kColBoxBgFocused);
        uint32_t bdCol = (state == 3) ? kColBorderEditing : (state == 2 ? kColBorderHover : kColBorderFocused);

        SetSolidRectColour(rec->bgRect, bgCol);
        SetSolidRectColour(rec->borderTop, bdCol);
        SetSolidRectColour(rec->borderBottom, bdCol);
        SetSolidRectColour(rec->borderLeft, bdCol);
        SetSolidRectColour(rec->borderRight, bdCol);

        SetSolidRectVisible(rec->bgRect, true);
        SetSolidRectVisible(rec->borderTop, true);
        SetSolidRectVisible(rec->borderBottom, true);
        SetSolidRectVisible(rec->borderLeft, true);
        SetSolidRectVisible(rec->borderRight, true);
    }

    if (state == 3 && g_edit.active && g_edit.rec == rec) {
        size_t selStart = std::min(g_edit.selAnchor, g_edit.caretPos);
        size_t selEnd   = std::max(g_edit.selAnchor, g_edit.caretPos);
        TextLayoutMetrics layout{};
        ComputeTextLayout(rec->valueElem, g_edit.text, g_edit.caretPos, selStart, selEnd, g.trackingMinus1, layout);

        bool showSel = (selEnd > selStart) && !g_edit.text.empty() && layout.hasSelBounds;
        if (showSel) {
            float selLeft  = std::clamp(g.valLocalX + layout.selLeft,  g.boxLeft + 3.0f, g.boxLeft + g.boxW - 6.0f);
            float selRight = std::clamp(g.valLocalX + layout.selRight, selLeft + 3.0f,   g.boxLeft + g.boxW - 3.0f);
            float selTop   = g.valLocalY + layout.inkTop - 2.0f;
            float selH     = std::clamp((layout.inkBottom - layout.inkTop) + 4.0f, 14.0f, g.boxH - 6.0f);
            SetSolidRectPos(rec->selRect, selLeft, selTop);
            SetSolidRectSize(rec->selRect, selRight - selLeft, selH);
            SetSolidRectVisible(rec->selRect, true);
            SetSolidRectVisible(rec->caretRect, false);
        } else {
            SetSolidRectVisible(rec->selRect, false);
            float cx = std::clamp(g.valLocalX + layout.caretX, g.boxLeft + 3.0f, g.boxLeft + g.boxW - 5.0f);
            float caretTop = g.valLocalY + layout.inkTop - 1.5f;
            float caretH   = std::clamp((layout.inkBottom - layout.inkTop) + 3.0f, 14.0f, g.boxH - 6.0f);
            SetSolidRectPos(rec->caretRect, cx, caretTop);
            SetSolidRectSize(rec->caretRect, 2.0f, caretH);
            SetSolidRectVisible(rec->caretRect, g_edit.caretVisible);
        }
    } else {
        SetSolidRectVisible(rec->selRect, false);
        SetSolidRectVisible(rec->caretRect, false);
    }
}

// ---- Edit session lifecycle ----

void SetEditActiveFlag(bool active) {
    g_edit.active = active;
    g_editActiveAtomic.store(active, std::memory_order_release);
}

void ClearKeyQueue() {
    std::lock_guard<std::mutex> lock(g_keyMutex);
    g_keyQueue.clear();
}

bool HasSelection() {
    return g_edit.selAnchor != g_edit.caretPos;
}

size_t SelStart() {
    return std::min(g_edit.selAnchor, g_edit.caretPos);
}

size_t SelEnd() {
    return std::max(g_edit.selAnchor, g_edit.caretPos);
}

void ClearSelection(size_t pos) {
    g_edit.caretPos = pos;
    g_edit.selAnchor = pos;
}

bool EraseSelection() {
    size_t s0 = std::min(SelStart(), g_edit.text.size());
    size_t s1 = std::min(SelEnd(), g_edit.text.size());
    if (s1 <= s0) return false;
    g_edit.text.erase(s0, s1 - s0);
    ClearSelection(s0);
    return true;
}

int NumericCharClass(char c) {
    if (c >= '0' && c <= '9') return 1;
    if (c == '.' || c == '-') return 2;
    return 0;
}

size_t FindWordLeft(const std::string& s, size_t pos) {
    size_t i = std::min(pos, s.size());
    if (i == 0) return 0;
    --i;
    int cls = NumericCharClass(s[i]);
    while (i > 0 && NumericCharClass(s[i - 1]) == cls) {
        --i;
    }
    return i;
}

size_t FindWordRight(const std::string& s, size_t pos) {
    size_t n = s.size();
    size_t i = std::min(pos, n);
    if (i >= n) return n;
    int cls = NumericCharClass(s[i]);
    ++i;
    while (i < n && NumericCharClass(s[i]) == cls) {
        ++i;
    }
    return i;
}

void BeginEdit(SliderRecord* rec, bool fromClick, float clickLocalX) {
    if (!rec || !rec->widget || !rec->rowElem || !rec->valueElem) return;
    if (!IsElemEffectivelyVisible(rec->rowElem) || !IsElemEnabled(rec->rowElem)) return;
    if (!EnsureSliderCalibrated(rec)) return;

    double cur = 0.0, mn = 0.0, mx = 0.0, st = 0.0;
    if (!ReadSliderRawBounds(rec, &cur, &mn, &mx, &st)) return;

    std::string formatted;
    CallSliderFormatter(rec, cur, formatted);
    double dispCur = rec->cal.dispA + (cur - rec->cal.rawA) * rec->cal.dispPerRaw;
    std::string initEditText = FormatDisplayNumberForEdit(rec->cal, dispCur);

    g_edit.rec = rec;
    g_edit.origRawVal = cur;
    g_edit.origDisplayText = formatted;
    g_edit.text = initEditText;
    g_edit.selAnchor = 0;
    g_edit.caretPos = g_edit.text.size();
    g_edit.mouseSelecting = false;
    g_edit.blinkAccum = 0.0;
    g_edit.caretVisible = true;
    g_edit.waitReleaseOnOpen = fromClick;
    g_edit.openDragStartX = clickLocalX;
    g_edit.openDragAnchorPos = g_edit.caretPos;
    g_edit.lastBoxClickTick = fromClick ? GetTickCount64() : 0;
    ClearKeyQueue();
    SetEditActiveFlag(true);

    SetTextElementText(rec->valueElem, g_edit.text.c_str());

    BoxGeometry g{};
    if (ComputeBoxGeometry(rec, g)) {
        if (fromClick) {
            g_edit.openDragAnchorPos = FindNearestCaretPos(
                rec->valueElem, g_edit.text, clickLocalX - g.valLocalX, g.trackingMinus1);
        }
        SyncSliderVisuals(rec, g, 3);
    }
}

void CommitEdit(bool suppressTrailingInput) {
    if (!g_edit.active || !g_edit.rec) return;
    SliderRecord* rec = g_edit.rec;
    std::string typed = g_edit.text;
    double origRaw = g_edit.origRawVal;

    SetEditActiveFlag(false);
    g_edit.rec = nullptr;
    ClearSelection(0);
    g_edit.mouseSelecting = false;
    g_edit.waitReleaseOnOpen = false;
    g_edit.lastBoxClickTick = 0;
    ClearKeyQueue();
    if (suppressTrailingInput) {
        g_suppressInputFrames = 2;
    }

    bool applied = false;
    if (!typed.empty() && typed != "-" && typed != "." && typed != "-.") {
        char* endPtr = nullptr;
        double dispVal = std::strtod(typed.c_str(), &endPtr);
        if (endPtr && endPtr != typed.c_str() && std::isfinite(dispVal) && rec->cal.valid) {
            double clampedDisp = std::clamp(dispVal, rec->cal.dispMin, rec->cal.dispMax);
            double newRaw = rec->cal.rawA + (clampedDisp - rec->cal.dispA) / rec->cal.dispPerRaw;
            ApplySliderRawValue(rec, newRaw);
            applied = true;
        }
    }

    if (!applied) {
        ApplySliderRawValue(rec, origRaw);
    }

    BoxGeometry g{};
    if (ComputeBoxGeometry(rec, g)) {
        SyncSliderVisuals(rec, g, (g_focusedSlider == rec) ? 1 : 0);
    } else {
        HideSliderVisuals(rec);
    }
}

void CancelEditInternal(bool suppressTrailingInput) {
    if (!g_edit.active) return;
    SliderRecord* rec = g_edit.rec;
    std::string origText = g_edit.origDisplayText;

    SetEditActiveFlag(false);
    g_edit.rec = nullptr;
    ClearSelection(0);
    g_edit.mouseSelecting = false;
    g_edit.waitReleaseOnOpen = false;
    g_edit.lastBoxClickTick = 0;
    ClearKeyQueue();
    if (suppressTrailingInput) {
        g_suppressInputFrames = 2;
    }

    if (rec && rec->widget && g_sliders.find(rec->widget) != g_sliders.end()) {
        if (rec->valueElem && !origText.empty()) {
            SetTextElementText(rec->valueElem, origText.c_str());
        }
        if (g_exeBase != 0) {
            reinterpret_cast<FnSliderSyncDisplay>(g_exeBase + kRvaSliderSyncTrackAndDisplay)(rec->widget);
        }
        BoxGeometry g{};
        if (ComputeBoxGeometry(rec, g)) {
            SyncSliderVisuals(rec, g, (g_focusedSlider == rec) ? 1 : 0);
        } else {
            HideSliderVisuals(rec);
        }
    }
}

// ---- Clipboard & key processing ----

void CopyTextToClipboard(const std::string& text) {
    if (text.empty()) return;
    if (!OpenClipboard(g_subclassedHwnd)) return;
    EmptyClipboard();
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, text.size() + 1);
    if (hMem) {
        void* p = GlobalLock(hMem);
        if (p) {
            std::memcpy(p, text.c_str(), text.size() + 1);
            GlobalUnlock(hMem);
            SetClipboardData(CF_TEXT, hMem);
        } else {
            GlobalFree(hMem);
        }
    }
    CloseClipboard();
}

std::string ReadClipboardAscii() {
    std::string out;
    if (!OpenClipboard(g_subclassedHwnd)) return out;
    HANDLE hData = GetClipboardData(CF_TEXT);
    if (hData) {
        const char* psz = static_cast<const char*>(GlobalLock(hData));
        if (psz) {
            out.assign(psz, strnlen(psz, 64));
            GlobalUnlock(hData);
        }
    }
    CloseClipboard();
    return out;
}

bool CanInsertChar(const SliderCalibration& cal,
                   const std::string& curText,
                   size_t selStart,
                   size_t selEnd,
                   char ch) {
    std::string base = curText;
    size_t s0 = std::min(selStart, base.size());
    size_t s1 = std::min(selEnd, base.size());
    if (s1 > s0) {
        base.erase(s0, s1 - s0);
    }
    size_t insertPos = s0;
    if (base.size() >= kMaxEditChars) return false;

    if (ch >= '0' && ch <= '9') {
        if (insertPos == 0 && !base.empty() && base[0] == '-') {
            return false; // never insert digit before leading '-'
        }
        return true;
    }
    if (ch == '.') {
        if (!cal.allowDecimal) return false;
        return base.find('.') == std::string::npos;
    }
    if (ch == '-') {
        if (!cal.allowNegative) return false;
        return insertPos == 0 && base.find('-') == std::string::npos;
    }
    return false;
}

bool InsertFilteredChar(char ch) {
    if (!g_edit.active || !g_edit.rec) return false;
    if (!CanInsertChar(g_edit.rec->cal, g_edit.text, SelStart(), SelEnd(), ch)) {
        return false;
    }
    EraseSelection();
    size_t pos = std::min(g_edit.caretPos, g_edit.text.size());
    g_edit.text.insert(pos, 1, ch);
    ClearSelection(pos + 1);
    return true;
}

void ProcessQueuedKeyEvents() {
    std::vector<KeyEvent> events;
    {
        std::lock_guard<std::mutex> lock(g_keyMutex);
        if (g_keyQueue.empty()) return;
        events.swap(g_keyQueue);
    }

    for (const auto& ev : events) {
        if (!g_edit.active) {
            if (ev.kind == KeyEvtKind::EnterActivate) {
                if (g_focusedSlider && !IsOptionsComboDropdownOpen()) {
                    BeginEdit(g_focusedSlider, false, 0.0f);
                }
            }
            continue;
        }

        if (!g_edit.rec) {
            CancelEditInternal(false);
            continue;
        }

        g_edit.mouseSelecting = false;
        bool textDirty = false;
        bool resetBlink = true;

        switch (ev.kind) {
        case KeyEvtKind::EnterActivate:
            break;
        case KeyEvtKind::Commit:
            CommitEdit(true);
            return;
        case KeyEvtKind::Cancel:
            CancelEditInternal(true);
            return;
        case KeyEvtKind::FocusLost:
            CommitEdit(false);
            return;
        case KeyEvtKind::Backspace:
            if (HasSelection()) {
                textDirty = EraseSelection();
            } else if (g_edit.caretPos > 0) {
                size_t from = ev.ctrl ? FindWordLeft(g_edit.text, g_edit.caretPos) : (g_edit.caretPos - 1);
                g_edit.text.erase(from, g_edit.caretPos - from);
                ClearSelection(from);
                textDirty = true;
            }
            break;
        case KeyEvtKind::Delete:
            if (HasSelection()) {
                textDirty = EraseSelection();
            } else if (g_edit.caretPos < g_edit.text.size()) {
                size_t to = ev.ctrl ? FindWordRight(g_edit.text, g_edit.caretPos) : (g_edit.caretPos + 1);
                g_edit.text.erase(g_edit.caretPos, to - g_edit.caretPos);
                ClearSelection(g_edit.caretPos);
                textDirty = true;
            }
            break;
        case KeyEvtKind::MoveLeft:
            if (!ev.shift && HasSelection()) {
                ClearSelection(ev.ctrl ? FindWordLeft(g_edit.text, g_edit.caretPos) : SelStart());
            } else {
                size_t next = ev.ctrl ? FindWordLeft(g_edit.text, g_edit.caretPos)
                                      : (g_edit.caretPos > 0 ? g_edit.caretPos - 1 : 0);
                g_edit.caretPos = next;
                if (!ev.shift) g_edit.selAnchor = next;
            }
            break;
        case KeyEvtKind::MoveRight:
            if (!ev.shift && HasSelection()) {
                ClearSelection(ev.ctrl ? FindWordRight(g_edit.text, g_edit.caretPos) : SelEnd());
            } else {
                size_t next = ev.ctrl ? FindWordRight(g_edit.text, g_edit.caretPos)
                                      : std::min(g_edit.caretPos + 1, g_edit.text.size());
                g_edit.caretPos = next;
                if (!ev.shift) g_edit.selAnchor = next;
            }
            break;
        case KeyEvtKind::MoveHome:
            g_edit.caretPos = 0;
            if (!ev.shift) g_edit.selAnchor = 0;
            break;
        case KeyEvtKind::MoveEnd:
            g_edit.caretPos = g_edit.text.size();
            if (!ev.shift) g_edit.selAnchor = g_edit.caretPos;
            break;
        case KeyEvtKind::SelectAll:
            g_edit.selAnchor = 0;
            g_edit.caretPos = g_edit.text.size();
            break;
        case KeyEvtKind::Copy:
            if (HasSelection()) {
                CopyTextToClipboard(g_edit.text.substr(SelStart(), SelEnd() - SelStart()));
            } else {
                CopyTextToClipboard(g_edit.text);
            }
            resetBlink = false;
            break;
        case KeyEvtKind::Cut:
            if (HasSelection()) {
                CopyTextToClipboard(g_edit.text.substr(SelStart(), SelEnd() - SelStart()));
                textDirty = EraseSelection();
            } else if (!g_edit.text.empty()) {
                CopyTextToClipboard(g_edit.text);
                g_edit.text.clear();
                ClearSelection(0);
                textDirty = true;
            }
            break;
        case KeyEvtKind::Paste: {
            std::string clip = ReadClipboardAscii();
            for (char c : clip) {
                if (InsertFilteredChar(c)) {
                    textDirty = true;
                }
            }
            break;
        }
        case KeyEvtKind::InsertChar:
            if (InsertFilteredChar(ev.ch)) {
                textDirty = true;
            }
            break;
        }

        if (resetBlink) {
            g_edit.blinkAccum = 0.0;
            g_edit.caretVisible = true;
        }
        if (textDirty && g_edit.rec && g_edit.rec->valueElem) {
            SetTextElementText(g_edit.rec->valueElem, g_edit.text.c_str());
        }
    }
}

// ---- Win32 WndProc Subclass ----

struct EnumHwndCtx {
    DWORD pid;
    HWND bestHwnd;
    int64_t bestArea;
};

BOOL CALLBACK EnumGameWindowProc(HWND hwnd, LPARAM lParam) {
    auto* ctx = reinterpret_cast<EnumHwndCtx*>(lParam);
    if (!IsWindowVisible(hwnd)) return TRUE;
    DWORD wpid = 0;
    GetWindowThreadProcessId(hwnd, &wpid);
    if (wpid != ctx->pid) return TRUE;
    RECT rc{};
    if (!GetClientRect(hwnd, &rc)) return TRUE;
    int64_t area = static_cast<int64_t>(rc.right - rc.left) * static_cast<int64_t>(rc.bottom - rc.top);
    if (area > ctx->bestArea) {
        ctx->bestArea = area;
        ctx->bestHwnd = hwnd;
    }
    return TRUE;
}

HWND FindMainGameHwnd() {
    EnumHwndCtx ctx{GetCurrentProcessId(), nullptr, 0};
    EnumWindows(EnumGameWindowProc, reinterpret_cast<LPARAM>(&ctx));
    return ctx.bestHwnd;
}

void PushKeyEvent(KeyEvtKind kind, char ch = '\0', bool shift = false, bool ctrl = false) {
    std::lock_guard<std::mutex> lock(g_keyMutex);
    if (g_keyQueue.size() < 64) {
        g_keyQueue.push_back({kind, ch, shift, ctrl});
    }
}

char TranslateVkToNumericChar(UINT vk, LPARAM lParam) {
    // Numpad direct fallback
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) {
        return static_cast<char>('0' + (vk - VK_NUMPAD0));
    }
    if (vk == VK_DECIMAL) return '.';
    if (vk == VK_SUBTRACT) return '-';

    BYTE keyState[256] = {};
    GetKeyboardState(keyState);
    // Clear Ctrl/Alt bits so ToUnicode produces raw layout characters cleanly
    keyState[VK_CONTROL] = 0;
    keyState[VK_LCONTROL] = 0;
    keyState[VK_RCONTROL] = 0;
    keyState[VK_MENU] = 0;
    keyState[VK_LMENU] = 0;
    keyState[VK_RMENU] = 0;

    UINT scanCode = static_cast<UINT>((lParam >> 16) & 0xFF);
    wchar_t wbuf[4] = {};
    int rc = ToUnicode(vk, scanCode, keyState, wbuf, 4, 0x4);
    if (rc == 1) {
        wchar_t wc = wbuf[0];
        if ((wc >= L'0' && wc <= L'9') || wc == L'.' || wc == L'-') {
            return static_cast<char>(wc);
        }
    }
    if (vk == VK_OEM_PERIOD) return '.';
    if (vk == VK_OEM_MINUS) return '-';
    return '\0';
}

bool IsModifierKey(UINT vk) {
    return vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT ||
           vk == VK_CONTROL || vk == VK_LCONTROL || vk == VK_RCONTROL ||
           vk == VK_MENU || vk == VK_LMENU || vk == VK_RMENU;
}

void PostCursorRefresh() {
    HWND hwnd = g_subclassedHwnd;
    if (hwnd && IsWindow(hwnd)) {
        PostMessageW(hwnd, WM_SETCURSOR, reinterpret_cast<WPARAM>(hwnd),
                     MAKELPARAM(HTCLIENT, WM_MOUSEMOVE));
    }
}

LRESULT CALLBACK Hook_WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_NCDESTROY) {
        g_cursorOverriddenByUs = false;
        g_savedNormalCursor = nullptr;
        WNDPROC orig = g_origWndProc;
        if (orig && hwnd == g_subclassedHwnd) {
            SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(orig));
            g_subclassedHwnd = nullptr;
            g_origWndProc = nullptr;
            return CallWindowProcW(orig, hwnd, msg, wParam, lParam);
        }
    }

    if (msg == WM_SETCURSOR && LOWORD(lParam) == HTCLIENT) {
        bool wantIBeam = false;
        if (g_hoverBoxAtomic.load(std::memory_order_acquire)) {
            ULONGLONG now = GetTickCount64();
            ULONGLONG lastTick = g_hoverBoxTick.load(std::memory_order_acquire);
            if (now - lastTick < 150) {
                wantIBeam = true;
            } else {
                g_hoverBoxAtomic.store(false, std::memory_order_release);
            }
        }

        if (wantIBeam) {
            if (!g_ibeamCursor) {
                g_ibeamCursor = LoadCursorA(nullptr, IDC_IBEAM);
            }
            if (g_ibeamCursor) {
                HCURSOR prev = SetCursor(g_ibeamCursor);
                if (!g_cursorOverriddenByUs && prev && prev != g_ibeamCursor) {
                    g_savedNormalCursor = prev;
                }
                g_cursorOverriddenByUs = true;
                return TRUE;
            }
        } else if (g_cursorOverriddenByUs) {
            g_cursorOverriddenByUs = false;
            LRESULT res = CallWindowProcW(g_origWndProc, hwnd, msg, wParam, lParam);
            if (g_ibeamCursor && GetCursor() == g_ibeamCursor) {
                SetCursor(g_savedNormalCursor ? g_savedNormalCursor : LoadCursorA(nullptr, IDC_ARROW));
            }
            return res;
        }
    }

    if (g_editActiveAtomic.load(std::memory_order_acquire)) {
        if (msg == WM_KILLFOCUS || (msg == WM_ACTIVATEAPP && wParam == FALSE)) {
            PushKeyEvent(KeyEvtKind::FocusLost);
            return CallWindowProcW(g_origWndProc, hwnd, msg, wParam, lParam);
        }

        if (msg == WM_SYSKEYDOWN || msg == WM_SYSCHAR) {
            // Allow Alt+Tab / Alt+F4 / system combos through
            return CallWindowProcW(g_origWndProc, hwnd, msg, wParam, lParam);
        }

        if (msg == WM_CHAR) {
            return 0;
        }

        if (msg == WM_KEYUP) {
            UINT vk = static_cast<UINT>(wParam);
            if (IsModifierKey(vk)) {
                return CallWindowProcW(g_origWndProc, hwnd, msg, wParam, lParam);
            }
            return 0;
        }

        if (msg == WM_KEYDOWN) {
            UINT vk = static_cast<UINT>(wParam);
            bool ctrl  = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            bool alt   = (GetKeyState(VK_MENU) & 0x8000) != 0;
            if (alt) {
                return CallWindowProcW(g_origWndProc, hwnd, msg, wParam, lParam);
            }

            if (ctrl) {
                if (vk == 'A')       { PushKeyEvent(KeyEvtKind::SelectAll); return 0; }
                if (vk == 'C')       { PushKeyEvent(KeyEvtKind::Copy); return 0; }
                if (vk == 'X')       { PushKeyEvent(KeyEvtKind::Cut); return 0; }
                if (vk == 'V')       { PushKeyEvent(KeyEvtKind::Paste); return 0; }
                if (vk == VK_LEFT)   { PushKeyEvent(KeyEvtKind::MoveLeft,  '\0', shift, true); return 0; }
                if (vk == VK_RIGHT)  { PushKeyEvent(KeyEvtKind::MoveRight, '\0', shift, true); return 0; }
                if (vk == VK_HOME)   { PushKeyEvent(KeyEvtKind::MoveHome,  '\0', shift, true); return 0; }
                if (vk == VK_END)    { PushKeyEvent(KeyEvtKind::MoveEnd,   '\0', shift, true); return 0; }
                if (vk == VK_BACK)   { PushKeyEvent(KeyEvtKind::Backspace, '\0', shift, true); return 0; }
                if (vk == VK_DELETE) { PushKeyEvent(KeyEvtKind::Delete,    '\0', shift, true); return 0; }
                return 0;
            }

            switch (vk) {
            case VK_RETURN: PushKeyEvent(KeyEvtKind::Commit); return 0;
            case VK_ESCAPE: PushKeyEvent(KeyEvtKind::Cancel); return 0;
            case VK_TAB:    PushKeyEvent(KeyEvtKind::Commit); return 0;
            case VK_BACK:   PushKeyEvent(KeyEvtKind::Backspace, '\0', shift, false); return 0;
            case VK_DELETE: PushKeyEvent(KeyEvtKind::Delete,    '\0', shift, false); return 0;
            case VK_LEFT:   PushKeyEvent(KeyEvtKind::MoveLeft,  '\0', shift, false); return 0;
            case VK_RIGHT:  PushKeyEvent(KeyEvtKind::MoveRight, '\0', shift, false); return 0;
            case VK_HOME:   PushKeyEvent(KeyEvtKind::MoveHome,  '\0', shift, false); return 0;
            case VK_END:    PushKeyEvent(KeyEvtKind::MoveEnd,   '\0', shift, false); return 0;
            default: {
                char ch = TranslateVkToNumericChar(vk, lParam);
                if (ch != '\0') {
                    PushKeyEvent(KeyEvtKind::InsertChar, ch);
                }
                return 0;
            }
            }
        }
    } else if (g_anySliderFocusedAtomic.load(std::memory_order_acquire)) {
        if (msg == WM_KEYDOWN && wParam == VK_RETURN && ((lParam & (1LL << 30)) == 0)) {
            ULONGLONG now = GetTickCount64();
            ULONGLONG lastTick = g_focusedSliderTick.load(std::memory_order_acquire);
            if (now - lastTick < 120) {
                bool mod = ((GetKeyState(VK_CONTROL) & 0x8000) != 0) ||
                           ((GetKeyState(VK_MENU) & 0x8000) != 0) ||
                           ((GetKeyState(VK_SHIFT) & 0x8000) != 0);
                if (!mod) {
                    PushKeyEvent(KeyEvtKind::EnterActivate);
                    return 0;
                }
            }
        }
    }

    return CallWindowProcW(g_origWndProc, hwnd, msg, wParam, lParam);
}

void EnsureWndProcHooked() {
    if (g_subclassedHwnd && IsWindow(g_subclassedHwnd)) return;
    HWND hwnd = FindMainGameHwnd();
    if (!hwnd) return;
    WNDPROC prev = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&Hook_WndProc)));
    if (prev) {
        g_subclassedHwnd = hwnd;
        g_origWndProc = prev;
        LogInfo("[SliderInput] Subclassed game HWND=%p", hwnd);
    }
}

// ---- IUIInputProvider VTable Hook ----

bool IsInputSuppressed() {
    return g_edit.active || g_suppressInputFrames > 0;
}

void* Hook_InputMgrDtor(void* mgr, uint32_t flags) {
    void* origVt = g_inputMgrOrigVt;
    if (mgr == g_hookedInputMgr && origVt) {
        SafeWritePtr(reinterpret_cast<uintptr_t>(mgr), origVt);
        g_hookedInputMgr = nullptr;
        g_inputMgrOrigVt = nullptr;
        void* origDtor = nullptr;
        if (SafeReadPtr(reinterpret_cast<uintptr_t>(origVt) + kVtableSlotInputDtor * sizeof(void*), &origDtor) && origDtor) {
            return reinterpret_cast<FnInputMgrDtor>(origDtor)(mgr, flags);
        }
    }
    return mgr;
}

uint8_t Hook_InputMgrIsActionJustPressed(void* mgr, const HashedString* act) {
    if (IsInputSuppressed()) return 0;
    void* fn = nullptr;
    if (g_inputMgrOrigVt && SafeReadPtr(reinterpret_cast<uintptr_t>(g_inputMgrOrigVt) + kVtableSlotInputJustPressed * sizeof(void*), &fn) && fn) {
        return reinterpret_cast<FnInputMgrActionBool>(fn)(mgr, act);
    }
    return 0;
}

uint8_t Hook_InputMgrIsActionHeld(void* mgr, const HashedString* act) {
    if (IsInputSuppressed()) return 0;
    void* fn = nullptr;
    if (g_inputMgrOrigVt && SafeReadPtr(reinterpret_cast<uintptr_t>(g_inputMgrOrigVt) + kVtableSlotInputHeld * sizeof(void*), &fn) && fn) {
        return reinterpret_cast<FnInputMgrActionBool>(fn)(mgr, act);
    }
    return 0;
}

float Hook_InputMgrGetActionAxis(void* mgr, const HashedString* act) {
    if (IsInputSuppressed()) return 0.0f;
    void* fn = nullptr;
    if (g_inputMgrOrigVt && SafeReadPtr(reinterpret_cast<uintptr_t>(g_inputMgrOrigVt) + kVtableSlotInputActionAxis * sizeof(void*), &fn) && fn) {
        return reinterpret_cast<FnInputMgrActionFloat>(fn)(mgr, act);
    }
    return 0.0f;
}

uint8_t Hook_InputMgrGetActiveMode(void* mgr) {
    if (g_edit.active) return 0xFF; // freezes FocusManager::Update cleanly while preserving focus
    void* fn = nullptr;
    if (g_inputMgrOrigVt && SafeReadPtr(reinterpret_cast<uintptr_t>(g_inputMgrOrigVt) + kVtableSlotInputMode * sizeof(void*), &fn) && fn) {
        return reinterpret_cast<FnInputMgrMode>(fn)(mgr);
    }
    return 0;
}

int32_t Hook_InputMgrGetWheelUp(void* mgr) {
    if (IsInputSuppressed()) return 0;
    void* fn = nullptr;
    if (g_inputMgrOrigVt && SafeReadPtr(reinterpret_cast<uintptr_t>(g_inputMgrOrigVt) + kVtableSlotInputWheelUp * sizeof(void*), &fn) && fn) {
        return reinterpret_cast<FnInputMgrWheel>(fn)(mgr);
    }
    return 0;
}

int32_t Hook_InputMgrGetWheelDown(void* mgr) {
    if (IsInputSuppressed()) return 0;
    void* fn = nullptr;
    if (g_inputMgrOrigVt && SafeReadPtr(reinterpret_cast<uintptr_t>(g_inputMgrOrigVt) + kVtableSlotInputWheelDown * sizeof(void*), &fn) && fn) {
        return reinterpret_cast<FnInputMgrWheel>(fn)(mgr);
    }
    return 0;
}

void EnsureInputMgrHooked(void* inputCtx) {
    if (!inputCtx) return;
    void* mgr = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(inputCtx) + kOffInputCtxMgr, &mgr) || !mgr) {
        return;
    }
    if (g_hookedInputMgr == mgr) return;

    void* origVt = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(mgr), &origVt) || !origVt) return;
    if (origVt == g_inputMgrClonedVt) return;

    size_t copied = 0;
    if (!SafeCloneVtable(origVt, g_inputMgrClonedVt, kInputMgrVtableSlotCount, &copied) || copied <= kVtableSlotInputWheelDown) {
        return;
    }

    g_hookedInputMgr = mgr;
    g_inputMgrOrigVt = origVt;

    g_inputMgrClonedVt[kVtableSlotInputDtor]        = reinterpret_cast<void*>(&Hook_InputMgrDtor);
    g_inputMgrClonedVt[kVtableSlotInputJustPressed] = reinterpret_cast<void*>(&Hook_InputMgrIsActionJustPressed);
    g_inputMgrClonedVt[kVtableSlotInputHeld]        = reinterpret_cast<void*>(&Hook_InputMgrIsActionHeld);
    g_inputMgrClonedVt[kVtableSlotInputActionAxis]  = reinterpret_cast<void*>(&Hook_InputMgrGetActionAxis);
    g_inputMgrClonedVt[kVtableSlotInputMode]        = reinterpret_cast<void*>(&Hook_InputMgrGetActiveMode);
    g_inputMgrClonedVt[kVtableSlotInputWheelUp]     = reinterpret_cast<void*>(&Hook_InputMgrGetWheelUp);
    g_inputMgrClonedVt[kVtableSlotInputWheelDown]   = reinterpret_cast<void*>(&Hook_InputMgrGetWheelDown);

    SafeWritePtr(reinterpret_cast<uintptr_t>(mgr), g_inputMgrClonedVt);
    static void* s_lastLoggedInputVt = nullptr;
    if (origVt != s_lastLoggedInputVt) {
        s_lastLoggedInputVt = origVt;
        LogInfo("[SliderInput] Hooked IUIInputProvider=%p (origVt=%p, slots=%zu)", mgr, origVt, copied);
    }
}

bool ResolveRawInputMgr(void* inputCtx, void** outMgr, void** outVt) {
    if (!inputCtx || !outMgr || !outVt || g_exeBase == 0) return false;
    void* mgr = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(inputCtx) + kOffInputCtxMgr, &mgr) || !mgr) return false;
    void* vt = (mgr == g_hookedInputMgr && g_inputMgrOrigVt) ? g_inputMgrOrigVt : nullptr;
    if (!vt && !SafeReadPtr(reinterpret_cast<uintptr_t>(mgr), &vt)) return false;
    if (!vt) return false;
    *outMgr = mgr;
    *outVt = vt;
    return true;
}

bool RawInputCursorClickJustPressed(void* inputCtx) {
    void* mgr = nullptr;
    void* vt = nullptr;
    void* fn = nullptr;
    if (!ResolveRawInputMgr(inputCtx, &mgr, &vt)) return false;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(vt) + kVtableSlotInputJustPressed * sizeof(void*), &fn) || !fn) return false;
    const auto* actClick = reinterpret_cast<const HashedString*>(g_exeBase + kRvaActionCursorClick);
    return reinterpret_cast<FnInputMgrActionBool>(fn)(mgr, actClick) != 0;
}

bool RawInputCursorClickHeld(void* inputCtx) {
    void* mgr = nullptr;
    void* vt = nullptr;
    void* fn = nullptr;
    if (!ResolveRawInputMgr(inputCtx, &mgr, &vt)) return false;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(vt) + kVtableSlotInputHeld * sizeof(void*), &fn) || !fn) return false;
    const auto* actClick = reinterpret_cast<const HashedString*>(g_exeBase + kRvaActionCursorClick);
    return reinterpret_cast<FnInputMgrActionBool>(fn)(mgr, actClick) != 0;
}

uint8_t RawInputGetActiveMode(void* inputCtx) {
    void* mgr = nullptr;
    void* vt = nullptr;
    void* fn = nullptr;
    if (!ResolveRawInputMgr(inputCtx, &mgr, &vt)) return 0xFF;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(vt) + kVtableSlotInputMode * sizeof(void*), &fn) || !fn) return 0xFF;
    return reinterpret_cast<FnInputMgrMode>(fn)(mgr);
}

// ---- Hit-testing & Slider Update / RefreshDisplay hooks ----

bool IsCursorInSliderBoxLocal(const BoxGeometry& g, float localX, float localY) {
    if (!g.valid) return false;
    return localX >= g.boxLeft && localX <= g.boxLeft + g.boxW &&
           localY >= g.boxTop  && localY <= g.boxTop  + g.boxH;
}

bool IsSliderRowFocusedOrHovered(void* inputCtx, SliderRecord* rec, bool* outTrackDragging) {
    if (outTrackDragging) *outTrackDragging = false;
    if (!inputCtx || !rec || !rec->widget || g_exeBase == 0) return false;

    bool directFocus = reinterpret_cast<FnInputIsFocused>(g_exeBase + kRvaInputIsFocused)(inputCtx, rec->widget) != 0;

    bool descendantFocus = false;
    if (!directFocus && rec->rowElem) {
        void* pFocusedElemPtr = nullptr;
        void* focusedElem = nullptr;
        if (SafeReadPtr(reinterpret_cast<uintptr_t>(inputCtx) + kOffInputCtxFocusedElemPtr, &pFocusedElemPtr) &&
            pFocusedElemPtr &&
            SafeReadPtr(reinterpret_cast<uintptr_t>(pFocusedElemPtr), &focusedElem) &&
            focusedElem) {
            void* cur = focusedElem;
            for (int i = 0; i < 12 && cur; ++i) {
                if (cur == rec->rowElem) {
                    descendantFocus = true;
                    break;
                }
                void* nextParent = nullptr;
                if (!SafeReadPtr(reinterpret_cast<uintptr_t>(cur) + kOffElemParent, &nextParent)) {
                    break;
                }
                cur = nextParent;
            }
        }
    }

    bool trackHoveredOrPressed = false;
    void* track = nullptr;
    if (SafeReadPtr(reinterpret_cast<uintptr_t>(rec->widget) + kOffSliderTrack, &track) && track) {
        void* trackBtn = nullptr;
        void* thumbBtn = nullptr;
        SafeReadPtr(reinterpret_cast<uintptr_t>(track) + kOffTrackTrackBtn, &trackBtn);
        SafeReadPtr(reinterpret_cast<uintptr_t>(track) + kOffTrackThumbBtn, &thumbBtn);

        uint8_t bits = 0;
        if (trackBtn && SafeReadUInt8(reinterpret_cast<uintptr_t>(trackBtn) + kOffBtnHoverPressBits, &bits)) {
            if ((bits & 0x04) != 0 && outTrackDragging) *outTrackDragging = true;
            if ((bits & 0x06) != 0) trackHoveredOrPressed = true;
        }
        if (thumbBtn && SafeReadUInt8(reinterpret_cast<uintptr_t>(thumbBtn) + kOffBtnHoverPressBits, &bits)) {
            if ((bits & 0x04) != 0 && outTrackDragging) *outTrackDragging = true;
            if ((bits & 0x06) != 0) trackHoveredOrPressed = true;
        }
    }

    return directFocus || descendantFocus || trackHoveredOrPressed;
}

SliderRecord* FindHoveredEditableSliderAt(const float cursorNorm[4], SliderRecord* exclude, float* outLocalX = nullptr) {
    if (!cursorNorm) return nullptr;
    for (auto& kv : g_sliders) {
        SliderRecord* r = kv.second;
        if (!r || r == exclude) continue;
        if (!r->rowElem || !r->valueElem) continue;
        if (!IsElemEffectivelyVisible(r->rowElem) || !IsElemEnabled(r->rowElem)) continue;
        BoxGeometry g{};
        if (!ComputeBoxGeometry(r, g)) continue;
        void* container = r->visualParent ? r->visualParent : r->rowElem;
        float lx = -1.0f, ly = -1.0f;
        if (!GetCursorLocalPosForElem(cursorNorm, container, &lx, &ly)) continue;
        if (!IsCursorInsideAncestorScissors(cursorNorm, container)) continue;
        if (IsCursorInSliderBoxLocal(g, lx, ly) && EnsureSliderCalibrated(r)) {
            if (outLocalX) *outLocalX = lx;
            return r;
        }
    }
    return nullptr;
}

void* Hook_SliderDtor(void* widget, uint32_t flags) {
    auto it = g_sliders.find(widget);
    if (it == g_sliders.end()) {
        return widget;
    }
    SliderRecord* rec = it->second;
    void* origVt = rec->origVtable;

    if (g_edit.active && g_edit.rec == rec) {
        SetEditActiveFlag(false);
        g_edit.rec = nullptr;
        ClearKeyQueue();
    }
    if (g_focusedSlider == rec) {
        g_focusedSlider = nullptr;
        g_anySliderFocusedAtomic.store(false, std::memory_order_release);
    }
    if (g_hoveredBoxSlider == rec) {
        g_hoveredBoxSlider = nullptr;
        if (g_hoverBoxAtomic.exchange(false, std::memory_order_acq_rel)) {
            PostCursorRefresh();
        }
    }

    g_sliders.erase(it);
    delete rec;

    if (origVt) {
        SafeWritePtr(reinterpret_cast<uintptr_t>(widget), origVt);
        void* origDtor = nullptr;
        if (SafeReadPtr(reinterpret_cast<uintptr_t>(origVt) + kVtableSlotDtor * sizeof(void*), &origDtor) && origDtor) {
            return reinterpret_cast<FnControlDtor>(origDtor)(widget, flags);
        }
    }
    return widget;
}

void Hook_SliderRefreshDisplay(void* widget) {
    auto it = g_sliders.find(widget);
    if (it == g_sliders.end()) return;
    SliderRecord* rec = it->second;

    // While actively editing this slider, keep the user's live edit buffer displayed
    if (g_edit.active && g_edit.rec == rec) {
        return;
    }

    if (rec->origVtable) {
        void* origFn = nullptr;
        if (SafeReadPtr(reinterpret_cast<uintptr_t>(rec->origVtable) + kVtableSlotRefreshDisplay * sizeof(void*), &origFn) && origFn) {
            reinterpret_cast<FnRefreshDisplay>(origFn)(widget);
        }
    }
}

void Hook_SliderUpdate(void* widget, float dt, void* inputCtx) {
    auto it = g_sliders.find(widget);
    if (it == g_sliders.end()) return;
    SliderRecord* rec = it->second;

    if (inputCtx) {
        EnsureWndProcHooked();
        EnsureInputMgrHooked(inputCtx);
    }

    if (g_suppressInputFrames > 0) {
        --g_suppressInputFrames;
    }

    bool trackDragging = false;
    bool rowActive = IsSliderRowFocusedOrHovered(inputCtx, rec, &trackDragging);
    if (rowActive) {
        g_focusedSlider = rec;
        g_anySliderFocusedAtomic.store(true, std::memory_order_release);
        g_focusedSliderTick.store(GetTickCount64(), std::memory_order_release);
    } else if (g_focusedSlider == rec) {
        g_focusedSlider = nullptr;
        g_anySliderFocusedAtomic.store(false, std::memory_order_release);
    }

    // Drain keyboard queue once per frame from the active or focused slider
    if ((g_edit.active && g_edit.rec == rec) || (!g_edit.active && rowActive)) {
        ProcessQueuedKeyEvents();
    }

    bool rowVis = rec->rowElem && IsElemEffectivelyVisible(rec->rowElem);
    bool rowEn  = rec->rowElem && IsElemEnabled(rec->rowElem);

    if (g_edit.active && g_edit.rec == rec && (!rowVis || !rowEn || IsOptionsComboDropdownOpen())) {
        CancelEditInternal(false);
    }

    alignas(16) float cursorNorm[4] = {};
    bool hasCursor = (inputCtx && rowVis) ? GetCursorNorm(inputCtx, cursorNorm) : false;
    BoxGeometry geom{};
    bool hasGeom = rowVis && ComputeBoxGeometry(rec, geom);
    void* container = rec->visualParent ? rec->visualParent : rec->rowElem;
    float localX = -1.0f, localY = -1.0f;
    bool hasElemLocal = hasCursor && hasGeom &&
                        GetCursorLocalPosForElem(cursorNorm, container, &localX, &localY);
    bool hasLocalCursor = hasElemLocal && IsCursorInsideAncestorScissors(cursorNorm, container);
    bool hoveredBox = hasLocalCursor && rowEn && !trackDragging &&
                      IsCursorInSliderBoxLocal(geom, localX, localY);

    bool mouseMode = inputCtx && (RawInputGetActiveMode(inputCtx) == 0);
    bool wantIBeam = hoveredBox && mouseMode && rowVis && rowEn &&
                     !IsOptionsComboDropdownOpen() && EnsureSliderCalibrated(rec);
    if (wantIBeam) {
        g_hoveredBoxSlider = rec;
        g_hoverBoxTick.store(GetTickCount64(), std::memory_order_release);
        if (!g_hoverBoxAtomic.exchange(true, std::memory_order_acq_rel)) {
            PostCursorRefresh();
        }
    } else if (g_hoveredBoxSlider == rec) {
        g_hoveredBoxSlider = nullptr;
        if (g_hoverBoxAtomic.exchange(false, std::memory_order_acq_rel)) {
            PostCursorRefresh();
        }
    }

    if (g_edit.active && g_edit.rec == rec) {
        // Blink caret
        float safeDt = std::clamp(dt, 0.0f, 0.1f);
        g_edit.blinkAccum += safeDt;
        if (g_edit.blinkAccum >= kCaretBlinkHalfPeriodSec) {
            g_edit.blinkAccum = std::fmod(g_edit.blinkAccum, kCaretBlinkHalfPeriodSec);
            g_edit.caretVisible = !g_edit.caretVisible;
        }

        if (g_edit.waitReleaseOnOpen) {
            if (!RawInputCursorClickHeld(inputCtx)) {
                g_edit.waitReleaseOnOpen = false;
            } else if (hasElemLocal && std::fabs(localX - g_edit.openDragStartX) > 4.0f) {
                g_edit.waitReleaseOnOpen = false;
                g_edit.mouseSelecting = true;
                g_edit.selAnchor = g_edit.openDragAnchorPos;
                g_edit.caretPos = FindNearestCaretPos(
                    rec->valueElem, g_edit.text, localX - geom.valLocalX, geom.trackingMinus1);
                g_edit.blinkAccum = 0.0;
                g_edit.caretVisible = true;
            }
        } else if (g_edit.mouseSelecting) {
            if (RawInputCursorClickHeld(inputCtx)) {
                if (hasElemLocal) {
                    g_edit.caretPos = FindNearestCaretPos(
                        rec->valueElem, g_edit.text, localX - geom.valLocalX, geom.trackingMinus1);
                    g_edit.blinkAccum = 0.0;
                    g_edit.caretVisible = true;
                }
            } else {
                g_edit.mouseSelecting = false;
            }
        } else if (inputCtx && RawInputCursorClickJustPressed(inputCtx)) {
            if (hoveredBox) {
                float relX = localX - geom.valLocalX;
                size_t pos = FindNearestCaretPos(rec->valueElem, g_edit.text, relX, geom.trackingMinus1);
                ULONGLONG now = GetTickCount64();
                bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
                if (!shift && g_edit.lastBoxClickTick != 0 &&
                    (now - g_edit.lastBoxClickTick) <= GetDoubleClickTime()) {
                    g_edit.selAnchor = 0;
                    g_edit.caretPos = g_edit.text.size();
                    g_edit.mouseSelecting = false;
                    g_edit.lastBoxClickTick = 0;
                } else {
                    g_edit.lastBoxClickTick = now;
                    if (shift) {
                        g_edit.caretPos = pos;
                    } else {
                        ClearSelection(pos);
                    }
                    g_edit.mouseSelecting = true;
                }
                g_edit.blinkAccum = 0.0;
                g_edit.caretVisible = true;
            } else {
                float otherLocalX = 0.0f;
                SliderRecord* other = hasCursor ? FindHoveredEditableSliderAt(cursorNorm, rec, &otherLocalX) : nullptr;
                CommitEdit(other == nullptr);
                if (other) {
                    if (inputCtx && g_exeBase != 0) {
                        reinterpret_cast<FnFocusSetFocus>(g_exeBase + kRvaFocusSetFocus)(inputCtx, other->widget);
                    }
                    BeginEdit(other, true, otherLocalX);
                }
            }
        }
    } else if (!g_edit.active && !IsOptionsComboDropdownOpen() && g_suppressInputFrames == 0) {
        if (hoveredBox && inputCtx && RawInputCursorClickJustPressed(inputCtx)) {
            if (EnsureSliderCalibrated(rec)) {
                if (!rowActive && g_exeBase != 0) {
                    reinterpret_cast<FnFocusSetFocus>(g_exeBase + kRvaFocusSetFocus)(inputCtx, widget);
                }
                BeginEdit(rec, true, localX);
            }
        }
    }

    // Call original slider Update (while editing, IUIInputProvider blocks track/arrow changes)
    if (rec->origVtable) {
        void* origUpdate = nullptr;
        if (SafeReadPtr(reinterpret_cast<uintptr_t>(rec->origVtable) + kVtableSlotUpdate * sizeof(void*), &origUpdate) && origUpdate) {
            reinterpret_cast<FnControlUpdate>(origUpdate)(widget, dt, inputCtx);
        }
    }

    // Sync visual state
    if (!rowVis || !rowEn || !hasGeom || IsOptionsComboDropdownOpen()) {
        HideSliderVisuals(rec);
    } else if (g_edit.active && g_edit.rec == rec) {
        SyncSliderVisuals(rec, geom, 3);
    } else if ((rowActive || hoveredBox) && EnsureSliderCalibrated(rec)) {
        SyncSliderVisuals(rec, geom, hoveredBox ? 2 : 1);
    } else {
        HideSliderVisuals(rec);
    }
}

void TryUpgradeSlider(void* sliderWidget) {
    if (!sliderWidget || g_exeBase == 0) return;
    if (g_sliders.find(sliderWidget) != g_sliders.end()) return;

    void* origVt = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(sliderWidget), &origVt) || !origVt) return;

    uintptr_t vtAddr = reinterpret_cast<uintptr_t>(origVt);
    bool isFloat = false;
    if (vtAddr == g_exeBase + kRvaFloatSliderVTable) {
        isFloat = true;
    } else if (vtAddr == g_exeBase + kRvaUintSliderVTable) {
        isFloat = false;
    } else {
        return;
    }

    void* rowElem = GetControlRootElement(sliderWidget);
    if (!rowElem) return;

    char valueId[64] = "value";
    void* valIdPtr = nullptr;
    if (SafeReadPtr(reinterpret_cast<uintptr_t>(sliderWidget) + kOffSliderValueElemId, &valIdPtr) && valIdPtr) {
        char tmp[64] = {};
        if (SafeReadCStr(static_cast<const char*>(valIdPtr), tmp, sizeof(tmp)) && tmp[0]) {
            std::memcpy(valueId, tmp, sizeof(valueId));
        }
    }

    void* valueElem = FindChildElement(rowElem, valueId);
    if (!valueElem || !IsElemVisible(valueElem)) {
        // Cleanly skips smart_slider_tuning.uitemplate where "value" has visible=false
        return;
    }

    auto* rec = new SliderRecord();
    rec->widget = sliderWidget;
    rec->rowElem = rowElem;
    void* visualParent = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(valueElem) + kOffElemParent, &visualParent) || !visualParent) {
        visualParent = rowElem;
    }
    rec->visualParent = visualParent;
    rec->valueElem = valueElem;
    rec->trackElem = FindChildElement(rowElem, "slider_control");
    rec->origVtable = origVt;
    rec->isFloat = isFloat;

    if (!SafeCloneVtable(origVt, rec->clonedVtable, kSliderVtableSlotCount)) {
        delete rec;
        return;
    }

    rec->clonedVtable[kVtableSlotDtor]           = reinterpret_cast<void*>(&Hook_SliderDtor);
    rec->clonedVtable[kVtableSlotUpdate]         = reinterpret_cast<void*>(&Hook_SliderUpdate);
    rec->clonedVtable[kVtableSlotRefreshDisplay] = reinterpret_cast<void*>(&Hook_SliderRefreshDisplay);
    SafeWritePtr(reinterpret_cast<uintptr_t>(sliderWidget), rec->clonedVtable);

    g_sliders[sliderWidget] = rec;
}

// ---- Stage 1 Pending TrackBar Hooks ----

void* Hook_PendingTrackDtor(void* track, uint32_t flags) {
    auto it = g_pendingTracks.find(track);
    if (it == g_pendingTracks.end()) return track;
    PendingTrackRecord* prec = it->second;
    void* origVt = prec->origVtable;
    g_pendingTracks.erase(it);
    delete prec;

    if (origVt) {
        SafeWritePtr(reinterpret_cast<uintptr_t>(track), origVt);
        void* origDtor = nullptr;
        if (SafeReadPtr(reinterpret_cast<uintptr_t>(origVt) + kVtableSlotDtor * sizeof(void*), &origDtor) && origDtor) {
            return reinterpret_cast<FnControlDtor>(origDtor)(track, flags);
        }
    }
    return track;
}

void Hook_PendingTrackUpdate(void* track, float dt, void* inputCtx) {
    auto it = g_pendingTracks.find(track);
    if (it == g_pendingTracks.end()) return;
    PendingTrackRecord* prec = it->second;
    void* origVt = prec->origVtable;
    void* slider = prec->slider;
    g_pendingTracks.erase(it);
    delete prec;

    if (origVt) {
        SafeWritePtr(reinterpret_cast<uintptr_t>(track), origVt);
    }

    if (slider) {
        TryUpgradeSlider(slider);
    }

    if (origVt) {
        void* origUpdate = nullptr;
        if (SafeReadPtr(reinterpret_cast<uintptr_t>(origVt) + kVtableSlotUpdate * sizeof(void*), &origUpdate) && origUpdate) {
            reinterpret_cast<FnControlUpdate>(origUpdate)(track, dt, inputCtx);
        }
    }
}

} // namespace

bool InitSliderTextInput(uintptr_t exeBase) {
    if (exeBase == 0) return false;
    g_exeBase = exeBase;
    g_initialized = true;
    LogInfo("[SliderInput] Initialized inline numeric slider text input.");
    return true;
}

void ShutdownSliderTextInput() {
    SetEditActiveFlag(false);
    g_anySliderFocusedAtomic.store(false, std::memory_order_release);
    g_hoveredBoxSlider = nullptr;
    if (g_hoverBoxAtomic.exchange(false, std::memory_order_acq_rel)) {
        PostCursorRefresh();
    }
    g_edit.rec = nullptr;
    ClearSelection(0);
    g_edit.mouseSelecting = false;
    g_edit.waitReleaseOnOpen = false;
    g_edit.lastBoxClickTick = 0;
    g_focusedSlider = nullptr;
    ClearKeyQueue();

    if (g_subclassedHwnd && g_origWndProc && IsWindow(g_subclassedHwnd)) {
        SetWindowLongPtrW(g_subclassedHwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_origWndProc));
    }
    g_subclassedHwnd = nullptr;
    g_origWndProc = nullptr;
    g_cursorOverriddenByUs = false;
    g_savedNormalCursor = nullptr;

    if (g_hookedInputMgr && g_inputMgrOrigVt) {
        SafeWritePtr(reinterpret_cast<uintptr_t>(g_hookedInputMgr), g_inputMgrOrigVt);
    }
    g_hookedInputMgr = nullptr;
    g_inputMgrOrigVt = nullptr;
}

void OnSliderConstructed(void* sliderWidget) {
    if (!g_initialized || !sliderWidget || g_exeBase == 0) return;

    void* track = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(sliderWidget) + kOffSliderTrack, &track) || !track) {
        return;
    }
    if (g_pendingTracks.find(track) != g_pendingTracks.end()) {
        return;
    }

    void* trackVt = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(track), &trackVt) ||
        reinterpret_cast<uintptr_t>(trackVt) != (g_exeBase + kRvaSliderTrackVTable)) {
        return;
    }

    auto* prec = new PendingTrackRecord();
    prec->track = track;
    prec->slider = sliderWidget;
    prec->origVtable = trackVt;
    if (!SafeCloneVtable(trackVt, prec->clonedVtable, kTrackVtableSlotCount)) {
        delete prec;
        return;
    }

    prec->clonedVtable[kVtableSlotDtor]   = reinterpret_cast<void*>(&Hook_PendingTrackDtor);
    prec->clonedVtable[kVtableSlotUpdate] = reinterpret_cast<void*>(&Hook_PendingTrackUpdate);
    SafeWritePtr(reinterpret_cast<uintptr_t>(track), prec->clonedVtable);
    g_pendingTracks[track] = prec;
}

bool IsSliderTextInputActive() {
    return g_initialized && g_edit.active;
}

bool HandleSliderTextInputBackPressed() {
    if (!g_initialized || !g_edit.active) return false;
    CancelEditInternal(true);
    return true;
}

void CancelSliderTextInput() {
    g_hoveredBoxSlider = nullptr;
    if (g_hoverBoxAtomic.exchange(false, std::memory_order_acq_rel)) {
        PostCursorRefresh();
    }
    if (!g_initialized || !g_edit.active) return;
    CancelEditInternal(false);
}

} // namespace glmod
