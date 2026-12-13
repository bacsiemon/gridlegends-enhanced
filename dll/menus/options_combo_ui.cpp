#include "menus/options_combo_ui.h"
#include "menus/gameplay_fov_menu.h"
#include "menus/slider_text_input.h"
#include "core/logger.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace glmod {
namespace {

// Verified offline RVAs in GridLegends.exe (base 0x140000000, size 438845000)
constexpr uintptr_t kRvaNoopFn                     = 0x0007D8B0;
constexpr uintptr_t kRvaInputGetWheelUp            = 0x000ACEC0; // int32_t(inputCtx) -> inputMgr->vtable[8]
constexpr uintptr_t kRvaInputGetWheelDown          = 0x000AD280; // int32_t(inputCtx) -> inputMgr->vtable[9]
constexpr uintptr_t kRvaCopyQwordFn                = 0x001D9970;
constexpr uintptr_t kRvaGetRootElement             = 0x00293B90;
constexpr uintptr_t kRvaComboValueRefreshDisplay   = 0x0035F670;
constexpr uintptr_t kRvaSetEngineString            = 0x00371F40;
constexpr uintptr_t kRvaComboIndexSetIndex         = 0x003C0C70; // ComboIndexControl::SetIndex(widget, int32_t idx)
constexpr uintptr_t kRvaCreateButtonWidget         = 0x0040FA40;
constexpr uintptr_t kRvaMenuHoverAnim              = 0x00424240; // plays 'play_hover_on' on screen root (native Options hover sound)
constexpr uintptr_t kRvaVideoGetResolutionByIdx    = 0x004983F0; // read-only: (screen+0x488, outWH[2], videoCfg, idx)
constexpr uintptr_t kRvaDestroyTemplateBuilder     = 0x008C1850;
constexpr uintptr_t kRvaAttachChildElement         = 0x008C9800;
constexpr uintptr_t kRvaFindChildById              = 0x008CE900;
constexpr uintptr_t kRvaFindElementByPath          = 0x008CE9F0;
constexpr uintptr_t kRvaGetLocalizedString         = 0x008D0D90;
constexpr uintptr_t kRvaUiIsEnabled                = 0x008D1260;
constexpr uintptr_t kRvaUiIsVisible                = 0x008D1280;
constexpr uintptr_t kRvaUiGetWidth                 = 0x008D2D70;
constexpr uintptr_t kRvaUiGetHeight                = 0x008D0D00;
constexpr uintptr_t kRvaBuildTemplate              = 0x008D3610;
constexpr uintptr_t kRvaUiMarkChildVisualDirty     = 0x008D4450; // propagates +0x301 childVisualDirty up parent chain
constexpr uintptr_t kRvaFocusNodeSetOnNavigate     = 0x008DECC0;
constexpr uintptr_t kRvaUiSetHeight                = 0x008DF460;
constexpr uintptr_t kRvaUiSetEnabled               = 0x008DF5A0;
constexpr uintptr_t kRvaUiSetMargin                = 0x008DFB60;
constexpr uintptr_t kRvaUiSetRotationZ             = 0x008E2800; // (UIElement*, float degrees)
constexpr uintptr_t kRvaUiSetVisible               = 0x008E3090;
constexpr uintptr_t kRvaUiSetWidth                 = 0x008E33D0;
constexpr uintptr_t kRvaBaseComboUpdate            = 0x008E4D70;
constexpr uintptr_t kRvaButtonControlUpdate        = 0x008E5FF0; // ButtonControl::Update (reads +0x1E4 acceptsCursorClick)
constexpr uintptr_t kRvaInitTemplateBuilder        = 0x008EEFA0;
constexpr uintptr_t kRvaInitTemplateRef            = 0x008EF1B0;
constexpr uintptr_t kRvaInputGetCursorNorm         = 0x008F5DC0; // float*(inputCtx, float outXY[4]) -> normalized [0..1]
constexpr uintptr_t kRvaInputGetActionAxis         = 0x008F63E0; // float(inputCtx, &action, control) -> right-stick scroll axis
constexpr uintptr_t kRvaInputCheckActionHeld       = 0x008F7860;
constexpr uintptr_t kRvaInputIsFocused             = 0x008F78C0;
constexpr uintptr_t kRvaInputIsHovered             = 0x008F7900;
constexpr uintptr_t kRvaInputIsActionJustPressed   = 0x008F7A20;
constexpr uintptr_t kRvaGetUiAllocator             = 0x008F8250;
constexpr uintptr_t kRvaFocusSetFocus              = 0x00901560;
constexpr uintptr_t kRvaComboIndexControlVTable    = 0x014BF3C0; // ComboIndexControl<uint32_t> primary vtable
constexpr uintptr_t kRvaRectElementVTable          = 0x015570F8;

// Writable .srdata CmuiFunc vtable & MSVC init guard for AddSmartScreenBoolToggle (0x1404DF800)
constexpr uintptr_t kRvaSrBoolToggleFactoryVTable  = 0x01A79F48;
constexpr uintptr_t kRvaSrBoolToggleFactoryGuard   = 0x01A79F68;
constexpr uintptr_t kRvaOrigBoolToggleInvoke       = 0x004DE8A0;
constexpr uintptr_t kRvaOrigBoolToggleMove         = 0x004DE7C0;
constexpr uintptr_t kRvaOrigBoolToggleDestroy      = 0x004DE7D0;

// Writable .srdata CmuiFunc vtables & guards for OptionsAudioScreen (0x140480C20)
constexpr uintptr_t kRvaSrAudioOnApplyVTable       = 0x01A773B8;
constexpr uintptr_t kRvaSrAudioOnApplyGuard        = 0x01A773D8;
constexpr uintptr_t kRvaOrigAudioOnApplyInvoke     = 0x0047A780;
constexpr uintptr_t kRvaSrAudioOnBackVTable        = 0x01A773E0;
constexpr uintptr_t kRvaSrAudioOnBackGuard         = 0x01A77400;
constexpr uintptr_t kRvaOrigAudioOnBackInvoke      = 0x0047A860;
constexpr uintptr_t kRvaSrAudioOnRestoreVTable     = 0x01A77408;
constexpr uintptr_t kRvaSrAudioOnRestoreGuard      = 0x01A77428;
constexpr uintptr_t kRvaOrigAudioOnRestoreInvoke   = 0x0047A870;
constexpr uintptr_t kRvaSrAudioInfoPanelVTable     = 0x01A77458;
constexpr uintptr_t kRvaSrAudioInfoPanelGuard      = 0x01A77478;
constexpr uintptr_t kRvaOrigAudioInfoPanelInvoke   = 0x0047A7B0;

// Writable .srdata CmuiFunc vtables & guards for EditDeviceScreen (Options -> Controls -> Edit Device, 0x14048A770)
constexpr uintptr_t kRvaSrEditDevOnApplyVTable     = 0x01A776D8;
constexpr uintptr_t kRvaSrEditDevOnApplyGuard      = 0x01A776F8;
constexpr uintptr_t kRvaOrigEditDevOnApplyInvoke   = 0x004823D0;
constexpr uintptr_t kRvaSrEditDevOnBackVTable      = 0x01A77700;
constexpr uintptr_t kRvaSrEditDevOnBackGuard       = 0x01A77720;
constexpr uintptr_t kRvaOrigEditDevOnBackInvoke    = 0x00482150;
constexpr uintptr_t kRvaSrEditDevInfoPanelVTable   = 0x01A77778;
constexpr uintptr_t kRvaSrEditDevInfoPanelGuard    = 0x01A77798;
constexpr uintptr_t kRvaOrigEditDevInfoPanelInvoke = 0x004822D0;
constexpr uintptr_t kRvaSrEditDevFfbBoolVTable     = 0x01A77A20;
constexpr uintptr_t kRvaSrEditDevFfbBoolGuard      = 0x01A77A40;
constexpr uintptr_t kRvaOrigEditDevFfbBoolInvoke   = 0x00482440;
constexpr uintptr_t kRvaOrigEditDevFfbBoolMove     = 0x00482430;
constexpr uintptr_t kRvaOrigEditDevFfbBoolDestroy  = 0x0047A790;

// Writable .srdata CmuiFunc vtable & MSVC init guard for BaseSliderExtendedControl track callback (0x1408B9C68)
// Fires once via copy() for every BaseSliderExtendedControl constructed (after previous_arrow/next_arrow attach).
constexpr uintptr_t kRvaSrSliderTrackCbVTable      = 0x01B03F28;
constexpr uintptr_t kRvaSrSliderTrackCbGuard       = 0x01B03F48;
constexpr uintptr_t kRvaOrigSliderTrackCbInvoke    = 0x008ADF50;

// Writable .srdata CmuiFunc vtables & guards for BaseComboExtendedControl arrow onClick callbacks (0x1408B80D6..0x1408B8190)
// Hooked to avoid playing 'play_value_changed' on the initial tap (when arrow 'pressed' already played audio 1 frame earlier).
constexpr uintptr_t kRvaSrComboPrevClickVTable     = 0x01B044F0;
constexpr uintptr_t kRvaSrComboPrevClickGuard      = 0x01B04510;
constexpr uintptr_t kRvaOrigComboPrevClickInvoke   = 0x008ADFF0; // -> 0x8C2C90
constexpr uintptr_t kRvaSrComboNextClickVTable     = 0x01B04518;
constexpr uintptr_t kRvaSrComboNextClickGuard      = 0x01B04538;
constexpr uintptr_t kRvaOrigComboNextClickInvoke   = 0x008AE350; // -> 0x8C2E00

// Verified HashedString UI input action RVAs in .rdata (16 bytes: { uint64_t hash; const char* name; })
constexpr uintptr_t kRvaActionSelect               = 0x0149AF30; // { 0x11c2662d, "select" }
constexpr uintptr_t kRvaActionBack                 = 0x0147B0B0; // { 0x5bb421a2, "back" }
constexpr uintptr_t kRvaActionCursorClick          = 0x01553C70; // { 0xefbd5b88, "cursor_click" }
constexpr uintptr_t kRvaActionNavLeft              = 0x01553C90; // { 0xc0355f82, "navigate_left" }
constexpr uintptr_t kRvaActionNavRight             = 0x01553CA0; // { 0xf0c586ef, "navigate_right" }
constexpr uintptr_t kRvaActionScrollUp             = 0x01553CF8; // { 0x9878770c, "scroll_up" }
constexpr uintptr_t kRvaActionScrollDown           = 0x01553D08; // { 0xdbee6a99, "scroll_down" }

// UIElement / Control offsets (verified offline)
constexpr uintptr_t kOffElemParent                 = 0x028; // UIElement* parent
constexpr uintptr_t kOffElemChildrenBegin          = 0x038; // std::vector<UIElement*> begin
constexpr uintptr_t kOffElemChildrenEnd            = 0x040; // std::vector<UIElement*> end
constexpr uintptr_t kOffElemScreenRect             = 0x2D8; // float4 (x, y, w, h) in 1920x1080 UI space
constexpr uintptr_t kOffElemVisualDirty            = 0x300; // uint8_t visualDirty (checked in RectElement::UpdateVisuals 0x8FFD4B)
constexpr uintptr_t kOffRectColour                 = 0x310; // uint32_t 0xAABBGGRR

constexpr uintptr_t kOffControlFocusPtr            = 0x020; // UIElement** focus/hover target ptr
constexpr uintptr_t kOffButtonAcceptsCursorClick   = 0x1E4; // uint8_t checked in ButtonControl::Update (0x8E6099, 0x8E60CD)

constexpr uintptr_t kOffComboPrevArrow             = 0x188; // ButtonControl*
constexpr uintptr_t kOffComboNextArrow             = 0x190; // ButtonControl*
constexpr uintptr_t kOffComboModelPtr              = 0x1B8; // IComboModel*
constexpr uintptr_t kOffArrowRepeatTimer           = 0x228; // SimpleButtonControl repeat timer (+0x00 initialDelay, +0x10 elapsedHeld)
constexpr uintptr_t kOffComboValueVecBegin         = 0x1D0; // ComboValueControl<T> option vector begin
constexpr uintptr_t kOffComboValueVecEnd           = 0x1D8; // ComboValueControl<T> option vector end
constexpr uintptr_t kOffComboIndexForceFlag        = 0x1D0; // ComboIndexControl<uint32_t> dirty/force flag
constexpr size_t    kComboValueOptionStride        = 0x28;  // { T value (8B aligned), EngineUiString label (0x20B) }

// OptionsVideoScreen offsets (verified offline in 0x4A1980, 0x4A1BC0, 0x499DA0..0x49E110)
constexpr uintptr_t kOffVideoDisplayDeviceWidget   = 0x3B8;
constexpr uintptr_t kOffVideoResolutionWidget      = 0x3C8;
constexpr uintptr_t kOffVideoAdvFirstWidget        = 0x3E0; // -> vec 0x5C8
constexpr uintptr_t kOffVideoAdvSecondWidget       = 0x3E8; // -> vec 0x5E8
constexpr uintptr_t kOffVideoPresetWidget          = 0x3F0; // -> vec 0x5A8 (stride 0x590)
constexpr uintptr_t kOffVideoAdvTableFirstWidget   = 0x3F8; // -> vec 0x608, +0x20 per +8 widget slot
constexpr uintptr_t kOffVideoAdvTableLastWidget    = 0x480; // -> vec 0x828
constexpr uintptr_t kOffVideoResHelper             = 0x488;
constexpr uintptr_t kOffVideoSavedCfg              = 0x4A8;
constexpr uintptr_t kOffVideoActiveCfg             = 0x4D8;
constexpr uintptr_t kOffVideoActiveResW            = 0x4FC;
constexpr uintptr_t kOffVideoPresetVecBegin        = 0x5A8;
constexpr uintptr_t kOffVideoPresetVecEnd          = 0x5B0;
constexpr size_t    kVideoPresetEntryStride        = 0x590;
constexpr size_t    kVideoAdvEntryStride           = 0x40;

constexpr size_t    kComboVtableSlotCount          = 26;    // BaseComboExtendedControl primary vtable [0..25]
constexpr size_t    kButtonVtableSlotCount         = 26;    // ButtonControl primary vtable [0..25]
constexpr size_t    kVtableSlotDtor                = 1;     // +0x08
constexpr size_t    kVtableSlotGetFocusNode        = 3;     // +0x18 (returns control + 0x60)
constexpr size_t    kVtableSlotUpdate              = 14;    // +0x70
constexpr size_t    kVtableSlotRefreshDisplay      = 21;    // +0xA8

constexpr int8_t    kMarginTop                     = 0;
constexpr int8_t    kMarginBottom                  = 1;
constexpr int8_t    kMarginLeft                    = 2;
constexpr int8_t    kMarginRight                   = 3;

constexpr uint32_t  kWidgetTypeCombo               = 2;
constexpr int       kMaxDropdownItems              = 8;

// Layout constants (1920x1080 virtual UI space; smart_toggle inner box is x=2..988, h=48)
// Both boolean switches and combo chevrons are right-aligned at x=974 (14 px inside row right edge),
// leaving native 'changed_option' diamond at its untouched (527.5, 22.5) position.
constexpr float     kSwitchTrackX                  = 932.0f;
constexpr float     kSwitchTrackY                  = 15.0f;
constexpr float     kSwitchTrackW                  = 42.0f;
constexpr float     kSwitchTrackH                  = 18.0f;
constexpr float     kSwitchThumbW                  = 16.0f;
constexpr float     kSwitchThumbH                  = 14.0f;
constexpr float     kSwitchThumbOffX               = 934.0f;
constexpr float     kSwitchThumbOnX                = 956.0f;
constexpr float     kSwitchThumbY                  = 17.0f;

constexpr float     kChevronCenterX                = 968.0f; // 2 rotated 8x2 strokes span ~962..974 (flush with switch right edge)
constexpr float     kChevronCenterY                = 24.0f;  // vertically centered in 48 px row
constexpr float     kChevronLegW                   = 8.0f;
constexpr float     kChevronLegH                   = 2.0f;
constexpr float     kChevronLegHalfSep             = 2.12f;  // 0.5 * (8 - 2) / sqrt(2) -> exact 90-deg mitered V apex

constexpr float     kDropdownWidth                 = 440.0f; // 548..988 (flush with smart_toggle inner right edge)
constexpr float     kDropdownItemW                 = 436.0f;
constexpr float     kDropdownItemWScroll           = 420.0f; // reserves 18 px right gutter for mouse-draggable scrollbar
constexpr float     kDropdownScrollGutterOffset    = 422.0f; // gutter x in [panelX + 422 .. panelX + 440]
constexpr float     kDropdownScrollBarXOffset      = 427.0f; // 6 px bar centered in gutter (427..433)
constexpr float     kDropdownScrollBarW            = 6.0f;
constexpr float     kDropdownItemH                 = 48.0f;
constexpr float     kDropdownPad                   = 2.0f;
constexpr float     kDropdownBorder                = 1.0f;
constexpr float     kDropdownMaxBottomY            = 980.0f;
constexpr float     kDropdownMinTopY               = 80.0f;

// Packed 0xAABBGGRR colours (verified in 0x1408FA9D8 & 0x1408FFE59)
constexpr uint32_t MakeRGBA(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    return (static_cast<uint32_t>(a) << 24) |
           (static_cast<uint32_t>(b) << 16) |
           (static_cast<uint32_t>(g) << 8)  |
           static_cast<uint32_t>(r);
}

constexpr uint32_t kColSwitchTrackOff      = MakeRGBA(52,  60,  72,  220);
constexpr uint32_t kColSwitchTrackOn       = MakeRGBA(24, 134, 232,  255); // GRID blue accent
constexpr uint32_t kColSwitchTrackNeutral  = MakeRGBA(70,  84, 104,  225);
constexpr uint32_t kColSwitchTrackDisabled = MakeRGBA(38,  42,  50,  140);
constexpr uint32_t kColSwitchThumbOff      = MakeRGBA(205, 212, 224, 255);
constexpr uint32_t kColSwitchThumbOn       = MakeRGBA(255, 255, 255, 255);
constexpr uint32_t kColSwitchThumbDisabled = MakeRGBA(130, 136, 148, 150);

// All chevron colours are 100% opaque (a=255) so the mitered apex where the two
// rotated strokes overlap never double-blends brighter than the legs.
constexpr uint32_t kColChevronIdle         = MakeRGBA(196, 204, 212, 255);
constexpr uint32_t kColChevronFocus        = MakeRGBA(245, 252, 255, 255);
constexpr uint32_t kColChevronDisabled     = MakeRGBA(110, 115, 122, 255);

constexpr uint32_t kColDropdownScrim       = MakeRGBA(0,    0,   0,   75);
constexpr uint32_t kColDropdownBorder      = MakeRGBA(255, 255, 255,  45); // Subtle native hairline border
constexpr uint32_t kColDropdownBg          = MakeRGBA(8,   10,  14,  238); // Matches dark translucent menu rows
constexpr uint32_t kColDropdownActiveBar   = MakeRGBA(24, 134, 232,  255); // Crisp GRID blue active-item indicator
constexpr uint32_t kColScrollTrack         = MakeRGBA(255, 255, 255,  28); // Subtle scrollbar track
constexpr uint32_t kColScrollThumbReleased = MakeRGBA(245, 252, 255, 255); // Crisp opaque white when released
constexpr uint32_t kColScrollThumbDrag     = MakeRGBA(24,  134, 232, 255); // GRID blue while holding down

struct CmuiFuncVtable {
    void* invoke;
    void* copy;
    void* move;
    void* destroy;
};

struct CmuiFunc {
    CmuiFuncVtable* vtable;
    uint64_t capture[8];
};
static_assert(sizeof(CmuiFunc) == 0x48, "CmuiFunc must be 0x48 bytes");

struct EngineUiString {
    char buf[16];
    uint64_t size;
    uint64_t cap;
};
static_assert(sizeof(EngineUiString) == 0x20, "EngineUiString must be 0x20 bytes");

struct WidgetEntry {
    uint32_t widgetType;
    uint32_t pad;
    CmuiFunc factory;
};
static_assert(sizeof(WidgetEntry) == 0x50, "WidgetEntry must be 0x50 bytes");

struct TabEntry {
    const char* title;
    WidgetEntry* begin;
    WidgetEntry* end;
    WidgetEntry* cap;
};
static_assert(sizeof(TabEntry) == 0x20, "TabEntry must be 0x20 bytes");

struct SmartScreenConfig {
    TabEntry* tabsBegin;
    TabEntry* tabsEnd;
    TabEntry* tabsCap;
    const char* infoPanelName;
    CmuiFunc infoPanelFn;
};

struct HashedString {
    uint64_t hash;
    const char* str;
};
static_assert(sizeof(HashedString) == 0x10, "HashedString must be 0x10 bytes");

// Engine function pointer typedefs
using FnWidgetFactoryInvoke = void*(*)(void* capture, void** pPanel, const char** pElemPath, void** pRowElem);
using FnGetRootElement      = void**(*)(void* obj, void** outPtr);
using FnFindChildById       = void*(*)(void* elem, const char* id);
using FnFindElementByPath   = void**(*)(void* obj, void** outPtr, const char* path);
using FnGetLocalizedString  = const char*(*)(void* screen, const char* lngKey);
using FnUiGetBool           = uint8_t(*)(void* elem);
using FnUiSetBool           = void(*)(void* elem, uint8_t val);
using FnUiGetFloat          = float(*)(void* elem);
using FnUiSetFloat          = void(*)(void* elem, float val);
using FnUiSetMargin         = void(*)(void* elem, int8_t side, float val);
using FnInitTemplateRef     = void*(*)(uint64_t* outHash, const char* templateId);
using FnInitTemplateBuilder = void*(*)(void* builder, const uint64_t* tplHash);
using FnSetEngineString     = void(*)(void* engStr, const char* cstr);
using FnBuildTemplate       = void**(*)(void* builder, void** outUniquePtr);
using FnDestroyTemplateBldr = void(*)(void* builder);
using FnAttachChildElement  = void*(*)(void* parentElem, void** pUniqueElem);
using FnCreateButtonWidget  = void*(*)(void* screen, void* panel, const char* elemPath, const char* label, CmuiFunc* onClick, uint8_t flag);
using FnGetUiAllocator      = void*(*)();
using FnControlUpdate       = void(*)(void* control, float dt, void* inputCtx);
using FnControlDtor         = void*(*)(void* control, uint32_t flags);
using FnGetFocusNode        = void*(*)(void* control);
using FnSetOnNavigate       = void(*)(void* focusNode, CmuiFunc* cb);
using FnSetHoverCallback    = void(*)(void* control, CmuiFunc* cb);
using FnRefreshDisplay      = void(*)(void* comboWidget);
using FnInputIsFocused      = uint8_t(*)(void* inputCtx, void* control);
using FnInputCheckAction    = uint8_t(*)(void* inputCtx, const HashedString* action, void* control);
using FnInputGetAxis        = float(*)(void* inputCtx, const HashedString* action, void* control);
using FnInputGetWheelTicks  = int32_t(*)(void* inputCtx);
using FnInputGetCursorNorm  = float*(*)(void* inputCtx, float* outNorm4);
using FnFocusSetFocus       = void(*)(void* inputCtx, void* control);
using FnModelStep           = void(*)(void* model);
using FnModelGetIndex       = int32_t(*)(void* model);
using FnModelGetCount       = int64_t(*)(void* model);
using FnTextElemSetText     = void(*)(void* textElem, const char* text);
using FnComboIndexSetIndex  = uint8_t(*)(void* widget, int32_t idx);
using FnVideoGetResByIdx    = void*(*)(void* resHelper, uint32_t* outWH, void* videoCfg, uint32_t idx);
using FnVoidCapture         = void(*)(void* capture);

enum class ComboKind {
    None,
    Switch2,
    DropdownMulti,
};

struct SolidRect {
    void* wrapper = nullptr; // Attached RefElement (controls margin/position & visibility)
    void* rect = nullptr;    // Verified inner RectElement (vtable == kRvaRectElementVTable)
    float w = 0.0f;
    float h = 0.0f;
    float rotZ = 0.0f;
    uint32_t rgba = 0xFFFFFFFFu;
};

struct ComboRecord {
    void* widget = nullptr;
    void* screen = nullptr;
    void* rowElem = nullptr;
    void* origVtable = nullptr;
    void* clonedVtable[kComboVtableSlotCount] = {};
    ComboKind kind = ComboKind::None;
    bool isBooleanPair = false;
    bool isComboValueControl = false;
    bool isComboIndexControl = false;

    // Switch visuals (kind == Switch2)
    SolidRect switchTrack{};
    SolidRect switchThumb{};
    int32_t lastRenderedIdx = -2;
    int8_t lastRenderedEnabled = -1;

    // Chevron visuals (kind == DropdownMulti): 2-leg rotated hollow 'v' chevron
    SolidRect chevronBars[2] = {};
    int8_t lastChevronState = -1; // 0=disabled, 1=idle, 2=focused
};

struct DropdownState {
    void* screen = nullptr;
    void* screenRoot = nullptr;
    void* tabElem = nullptr;

    bool poolCreated = false;
    SolidRect scrimRect{};
    SolidRect borderRect{};
    SolidRect bgRect{};
    SolidRect activeBarRect{};
    SolidRect scrollTrackRect{};
    SolidRect scrollThumbRect{};
    void* itemElems[kMaxDropdownItems] = {};
    void* itemButtons[kMaxDropdownItems] = {};
    void* itemLabelTextElems[kMaxDropdownItems] = {};
    void* itemShineContainers[kMaxDropdownItems][2] = {}; // smart_button_990x48 NullElement0/NullElement1 (idle_anim_light)
    void* itemShineRects[kMaxDropdownItems][2] = {};      // rect2/rect3 (260x900) inside shine containers
    bool itemShineVisible[kMaxDropdownItems] = {};
    bool itemButtonHasCursorClickFlag = false;
    void* item0OrigVtable = nullptr;
    void* item0ClonedVtable[kButtonVtableSlotCount] = {};

    // Active open popup state
    bool isOpen = false;
    bool waitReleaseBeforeClick = false;
    int openFrameGuard = 0;
    int backSuppressFrames = 0;
    int suppressClickAfterDragFrames = 0;
    float wheelCooldown = 0.0f;
    float panelX = 0.0f;
    float panelY = 0.0f;
    float panelH = 0.0f;
    float scrollTrackY = 0.0f;
    float scrollTrackH = 0.0f;
    float scrollThumbY = 0.0f;
    float scrollThumbH = 0.0f;
    bool draggingScrollbar = false;
    float dragGrabOffsetY = 0.0f;
    int8_t lastScrollThumbState = -1; // 0=idle, 1=hover, 2=drag
    ComboRecord* activeCombo = nullptr;
    std::vector<std::string> options;
    int32_t currentIdx = 0;
    int32_t scrollOffset = 0;
    int visibleCount = 0;
    int lastFocusedSlot = 0;
    bool pendingFocusSync = false;
    int pendingFocusSlot = 0;
    bool pendingRestoreComboFocus = false;
    void* pendingRestoreComboWidget = nullptr;

    void Reset() {
        screen = nullptr;
        screenRoot = nullptr;
        tabElem = nullptr;
        poolCreated = false;
        scrimRect = {};
        borderRect = {};
        bgRect = {};
        activeBarRect = {};
        scrollTrackRect = {};
        scrollThumbRect = {};
        for (int i = 0; i < kMaxDropdownItems; ++i) {
            itemElems[i] = nullptr;
            itemButtons[i] = nullptr;
            itemLabelTextElems[i] = nullptr;
            itemShineContainers[i][0] = nullptr;
            itemShineContainers[i][1] = nullptr;
            itemShineRects[i][0] = nullptr;
            itemShineRects[i][1] = nullptr;
            itemShineVisible[i] = false;
        }
        itemButtonHasCursorClickFlag = false;
        item0OrigVtable = nullptr;
        isOpen = false;
        waitReleaseBeforeClick = false;
        openFrameGuard = 0;
        backSuppressFrames = 0;
        suppressClickAfterDragFrames = 0;
        wheelCooldown = 0.0f;
        panelX = 0.0f;
        panelY = 0.0f;
        panelH = 0.0f;
        scrollTrackY = 0.0f;
        scrollTrackH = 0.0f;
        scrollThumbY = 0.0f;
        scrollThumbH = 0.0f;
        draggingScrollbar = false;
        dragGrabOffsetY = 0.0f;
        lastScrollThumbState = -1;
        activeCombo = nullptr;
        options.clear();
        currentIdx = 0;
        scrollOffset = 0;
        visibleCount = 0;
        lastFocusedSlot = 0;
        pendingFocusSync = false;
        pendingFocusSlot = 0;
        pendingRestoreComboFocus = false;
        pendingRestoreComboWidget = nullptr;
    }
};

uintptr_t g_exeBase = 0;
bool g_initialized = false;
void* g_videoScreen = nullptr;
void* g_audioScreen = nullptr;
void* g_editDevScreen = nullptr;

CmuiFuncVtable g_comboFactorySpyVtable{};
CmuiFuncVtable g_dropdownItemClickVtable{};
CmuiFuncVtable g_dropdownItemNavVtable{};
CmuiFuncVtable g_dropdownHoverAnimVtable{};

std::unordered_map<void*, ComboRecord*> g_comboMap;
DropdownState g_dd;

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

bool SafeWriteUInt8(uintptr_t addr, uint8_t val) {
    if (addr < 0x10000) return false;
    __try {
        *reinterpret_cast<uint8_t*>(addr) = val;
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

bool SafeCloneVtable(void* origVt, void** dst, size_t count) {
    if (!origVt || !dst || count == 0) return false;
    __try {
        std::memcpy(dst, origVt, count * sizeof(void*));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadEngineString(const void* engStrPtr, char* outBuf, size_t outCap) {
    if (!engStrPtr || !outBuf || outCap == 0) return false;
    outBuf[0] = '\0';
    __try {
        const auto* s = reinterpret_cast<const EngineUiString*>(engStrPtr);
        uint64_t len = s->size;
        uint64_t cap = s->cap;
        if (len > 512) return false;
        const char* src = (cap >= 16)
            ? *reinterpret_cast<const char* const*>(s->buf)
            : s->buf;
        if (!src) return false;
        size_t copyLen = static_cast<size_t>(len);
        if (copyLen >= outCap) copyLen = outCap - 1;
        std::memcpy(outBuf, src, copyLen);
        outBuf[copyLen] = '\0';
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outBuf[0] = '\0';
        return false;
    }
}

void CopyCapture2(void* dst, const void* src) {
    std::memcpy(dst, src, 16);
}

void NoopDestroy(void*) {}

// ---- Native cmui_kernel wrappers ----

void* GetControlRootElement(void* control) {
    if (!control || g_exeBase == 0) return nullptr;
    auto fnGetRoot = reinterpret_cast<FnGetRootElement>(g_exeBase + kRvaGetRootElement);
    uint64_t buf[8] = {};
    void** slot = fnGetRoot(control, reinterpret_cast<void**>(buf));
    return slot ? *slot : nullptr;
}

void* FindChildElement(void* parentElem, const char* id) {
    if (!parentElem || !id || !id[0] || g_exeBase == 0) return nullptr;
    auto fnFind = reinterpret_cast<FnFindChildById>(g_exeBase + kRvaFindChildById);
    return fnFind(parentElem, id);
}

void* FindElementByPath(void* control, const char* path) {
    if (!control || !path || !path[0] || g_exeBase == 0) return nullptr;
    auto fnFind = reinterpret_cast<FnFindElementByPath>(g_exeBase + kRvaFindElementByPath);
    uint64_t buf[8] = {};
    void** slot = fnFind(control, reinterpret_cast<void**>(buf), path);
    return slot ? *slot : nullptr;
}

void SetElemVisible(void* elem, bool vis) {
    if (!elem || g_exeBase == 0) return;
    reinterpret_cast<FnUiSetBool>(g_exeBase + kRvaUiSetVisible)(elem, vis ? 1 : 0);
}

void SetElemEnabled(void* elem, bool en) {
    if (!elem || g_exeBase == 0) return;
    reinterpret_cast<FnUiSetBool>(g_exeBase + kRvaUiSetEnabled)(elem, en ? 1 : 0);
}

bool IsElemEnabled(void* elem) {
    if (!elem || g_exeBase == 0) return false;
    return reinterpret_cast<FnUiGetBool>(g_exeBase + kRvaUiIsEnabled)(elem) != 0;
}

bool IsElemVisible(void* elem) {
    if (!elem || g_exeBase == 0) return false;
    return reinterpret_cast<FnUiGetBool>(g_exeBase + kRvaUiIsVisible)(elem) != 0;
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

void SetElemRotationZ(void* elem, float degrees) {
    if (!elem || g_exeBase == 0) return;
    reinterpret_cast<FnUiSetFloat>(g_exeBase + kRvaUiSetRotationZ)(elem, degrees);
}

void SetRectColour(void* rectElem, uint32_t rgba) {
    if (!rectElem) return;
    SafeWriteUInt32(reinterpret_cast<uintptr_t>(rectElem) + kOffRectColour, rgba);
    // Mark RectElement visual-dirty (+0x300 = 1) and propagate child-visual-dirty (+0x301 = 1)
    // up the parent chain via native 0x1408D4450 so RectElement::UpdateVisuals (0x1408FFD40)
    // pushes the updated colour to the render quad on the very next frame even if pos/size didn't change.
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
    // TemplateBuilder::Init (0x1408EEFE9) defaults +0x38/+0x39 to 0x0303 (halign=stretch, valign=stretch),
    // which stretches RefElements to screen edges and makes hover hitboxes extend to x=1920.
    // Match engine caller 0x1403873DC: set halign=0 (left), valign=0 (top) so hitbox matches exact (w, h).
    builder[0x38] = 0;
    builder[0x39] = 0;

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
        if (sr.rotZ != 0.0f) {
            SetElemRotationZ(sr.rect, sr.rotZ);
        }
        return true;
    }
    return false;
}

void SetSolidRectVisible(SolidRect& sr, bool vis) {
    EnsureSolidRectResolved(sr);
    if (sr.wrapper) SetElemVisible(sr.wrapper, vis);
    if (sr.rect && sr.rect != sr.wrapper) SetElemVisible(sr.rect, vis);
}

void SetSolidRectEnabled(SolidRect& sr, bool en) {
    EnsureSolidRectResolved(sr);
    if (sr.wrapper) SetElemEnabled(sr.wrapper, en);
    if (sr.rect && sr.rect != sr.wrapper) SetElemEnabled(sr.rect, en);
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

SolidRect CreateSolidRect(void* parentElem, const char* id, float left, float top, float w, float h, uint32_t rgba, float rotZ = 0.0f) {
    SolidRect sr{};
    sr.w = w;
    sr.h = h;
    sr.rotZ = rotZ;
    sr.rgba = rgba;
    sr.wrapper = InstantiateTemplateInto(parentElem, "season_reward_level_pill", id);
    if (!sr.wrapper) return sr;
    SetElemPos(sr.wrapper, left, top);
    SetElemSize(sr.wrapper, w, h);
    EnsureSolidRectResolved(sr);
    return sr;
}

void ResizeSmartButtonWidth(void* elem, float outerW, float innerW, int depth = 0) {
    if (!elem || depth > 4) return;
    auto fnGetW = reinterpret_cast<FnUiGetFloat>(g_exeBase + kRvaUiGetWidth);
    auto fnSetW = reinterpret_cast<FnUiSetFloat>(g_exeBase + kRvaUiSetWidth);
    float curW = fnGetW(elem);
    // Match both initial template widths (986..998) AND previously resized dropdown widths (416..440),
    // while skipping the 260 px diagonal highlight sweep rect and auto-sized (-1) label text!
    if (curW >= 400.0f) {
        fnSetW(elem, outerW);
    }

    void* beginPtr = nullptr;
    void* endPtr = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(elem) + kOffElemChildrenBegin, &beginPtr)) return;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(elem) + kOffElemChildrenEnd, &endPtr)) return;
    if (!beginPtr || !endPtr || endPtr <= beginPtr) return;

    auto** cur = reinterpret_cast<void**>(beginPtr);
    auto** end = reinterpret_cast<void**>(endPtr);
    if (end - cur > 32) return;
    for (; cur < end; ++cur) {
        if (*cur) {
            ResizeSmartButtonWidth(*cur, outerW, innerW, depth + 1);
        }
    }

    if (depth == 0) {
        if (void* unhl = FindChildElement(elem, "row_unhighlight")) {
            fnSetW(unhl, innerW);
        }
        if (void* hlBg = FindChildElement(elem, "row_highlight_bg")) {
            void* hlBgParent = nullptr;
            if (SafeReadPtr(reinterpret_cast<uintptr_t>(hlBg) + kOffElemParent, &hlBgParent) && hlBgParent && hlBgParent != elem) {
                fnSetW(hlBgParent, innerW);
            }
        }
    }
}

// Recursively locates smart_button_990x48's two diagonal shine scissor containers
// (NullElement0/NullElement1) and their 260x900 RectElement children (rect2/rect3)
// so shine is shown strictly on the focused slot.
void FindSmartButtonShineElementsRec(void* elem, void* outContainers[2], void* outRects[2], int& found, int depth) {
    if (!elem || depth > 5 || found >= 2 || g_exeBase == 0) return;

    void* vtPtr = nullptr;
    if (SafeReadPtr(reinterpret_cast<uintptr_t>(elem), &vtPtr) &&
        reinterpret_cast<uintptr_t>(vtPtr) == (g_exeBase + kRvaRectElementVTable)) {
        auto fnGetW = reinterpret_cast<FnUiGetFloat>(g_exeBase + kRvaUiGetWidth);
        auto fnGetH = reinterpret_cast<FnUiGetFloat>(g_exeBase + kRvaUiGetHeight);
        float rw = fnGetW(elem);
        float rh = fnGetH(elem);
        if (rw >= 240.0f && rw <= 280.0f && rh >= 850.0f && rh <= 950.0f) {
            void* parent = nullptr;
            SafeReadPtr(reinterpret_cast<uintptr_t>(elem) + kOffElemParent, &parent);
            outContainers[found] = parent ? parent : elem;
            outRects[found] = elem;
            ++found;
        }
        return;
    }

    void* beginPtr = nullptr;
    void* endPtr = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(elem) + kOffElemChildrenBegin, &beginPtr)) return;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(elem) + kOffElemChildrenEnd, &endPtr)) return;
    if (!beginPtr || !endPtr || endPtr <= beginPtr) return;

    auto** cur = reinterpret_cast<void**>(beginPtr);
    auto** end = reinterpret_cast<void**>(endPtr);
    if (end - cur > 32) return;

    for (; cur < end && found < 2; ++cur) {
        if (*cur) {
            FindSmartButtonShineElementsRec(*cur, outContainers, outRects, found, depth + 1);
        }
    }
}

void FindSmartButtonShineElements(void* buttonRootElem, void* outContainers[2], void* outRects[2]) {
    outContainers[0] = nullptr;
    outContainers[1] = nullptr;
    outRects[0] = nullptr;
    outRects[1] = nullptr;
    int found = 0;
    FindSmartButtonShineElementsRec(buttonRootElem, outContainers, outRects, found, 0);
}

void SetDropdownSlotShineVisible(int slot, bool visible) {
    if (slot < 0 || slot >= kMaxDropdownItems) return;
    if (g_dd.itemShineVisible[slot] == visible) return;
    g_dd.itemShineVisible[slot] = visible;
    for (int k = 0; k < 2; ++k) {
        if (g_dd.itemShineContainers[slot][k]) {
            SetElemVisible(g_dd.itemShineContainers[slot][k], visible);
        }
        if (!visible && g_dd.itemShineRects[slot][k]) {
            SetElemPos(g_dd.itemShineRects[slot][k], -232.0f, -577.0f);
        }
    }
}

void SetAllDropdownItemsAcceptCursorClick(bool allow) {
    if (!g_dd.itemButtonHasCursorClickFlag) return;
    uint8_t val = allow ? 1 : 0;
    for (int i = 0; i < kMaxDropdownItems; ++i) {
        if (g_dd.itemButtons[i]) {
            SafeWriteUInt8(reinterpret_cast<uintptr_t>(g_dd.itemButtons[i]) + kOffButtonAcceptsCursorClick, val);
        }
    }
}

bool GetCursorUiPos(void* inputCtx, float* outX, float* outY) {
    if (!inputCtx || !g_dd.screenRoot || !outX || !outY || g_exeBase == 0) return false;
    float rootX = 0.0f, rootY = 0.0f, rootW = 1920.0f, rootH = 1080.0f;
    if (SafeReadFloat(reinterpret_cast<uintptr_t>(g_dd.screenRoot) + kOffElemScreenRect + 0,  &rootX) &&
        SafeReadFloat(reinterpret_cast<uintptr_t>(g_dd.screenRoot) + kOffElemScreenRect + 4,  &rootY) &&
        SafeReadFloat(reinterpret_cast<uintptr_t>(g_dd.screenRoot) + kOffElemScreenRect + 8,  &rootW) &&
        SafeReadFloat(reinterpret_cast<uintptr_t>(g_dd.screenRoot) + kOffElemScreenRect + 12, &rootH) &&
        rootW > 10.0f && rootH > 10.0f) {
        alignas(16) float norm[4] = {};
        float* res = reinterpret_cast<FnInputGetCursorNorm>(g_exeBase + kRvaInputGetCursorNorm)(inputCtx, norm);
        if (!res) return false;
        *outX = rootX + res[0] * rootW;
        *outY = rootY + res[1] * rootH;
        return true;
    }
    return false;
}

// ---- IComboModel helpers ----

void* GetComboModel(void* widget) {
    void* model = nullptr;
    if (!widget || !SafeReadPtr(reinterpret_cast<uintptr_t>(widget) + kOffComboModelPtr, &model)) {
        return nullptr;
    }
    return model;
}

int64_t GetModelOptionCount(void* model) {
    if (!model) return 0;
    void* vtPtr = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(model), &vtPtr) || !vtPtr) return 0;
    void* fnPtr = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(vtPtr) + 0x18, &fnPtr) || !fnPtr) return 0;
    return reinterpret_cast<FnModelGetCount>(fnPtr)(model);
}

int32_t GetModelCurrentIndex(void* model) {
    if (!model) return -1;
    void* vtPtr = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(model), &vtPtr) || !vtPtr) return -1;
    void* fnPtr = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(vtPtr) + 0x10, &fnPtr) || !fnPtr) return -1;
    return reinterpret_cast<FnModelGetIndex>(fnPtr)(model);
}

void StepModelToIndex(void* widget, int32_t targetIdx, bool isComboIndexCtrl = false) {
    if (!widget || targetIdx < 0) return;

    // For ComboIndexControl<uint32_t>, jump directly to targetIdx in one shot via 0x3C0C70
    // (avoids stepping through intermediate resolutions or mutating intermediate graphics presets!).
    if (isComboIndexCtrl && g_exeBase != 0) {
        // If this is Video Graphics Preset (0x3F0), clear OptionsVideoScreen::isCustom (+0x970)
        // before calling SetIndex so OnGraphicsPresetChanged (0x4A05A9) doesn't bump targetIdx by +1.
        if (g_videoScreen) {
            void* presetWidget = nullptr;
            if (SafeReadPtr(reinterpret_cast<uintptr_t>(g_videoScreen) + kOffVideoPresetWidget, &presetWidget) &&
                presetWidget == widget) {
                SafeWriteUInt8(reinterpret_cast<uintptr_t>(g_videoScreen) + 0x970, 0);
            }
        }
        // Set dirty/force flag so selecting a Graphics Preset always applies even from "Custom"
        SafeWriteUInt8(reinterpret_cast<uintptr_t>(widget) + kOffComboIndexForceFlag, 1);
        reinterpret_cast<FnComboIndexSetIndex>(g_exeBase + kRvaComboIndexSetIndex)(widget, targetIdx);
        return;
    }

    void* model = GetComboModel(widget);
    if (!model) return;

    void* vtPtr = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(model), &vtPtr) || !vtPtr) return;
    void* fnNextPtr = nullptr;
    void* fnPrevPtr = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(vtPtr) + 0x00, &fnNextPtr) || !fnNextPtr) return;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(vtPtr) + 0x08, &fnPrevPtr) || !fnPrevPtr) return;

    auto fnNext = reinterpret_cast<FnModelStep>(fnNextPtr);
    auto fnPrev = reinterpret_cast<FnModelStep>(fnPrevPtr);

    int32_t cur = GetModelCurrentIndex(model);
    if (cur < 0 || cur == targetIdx) return;

    int guard = 0;
    while (cur < targetIdx && guard++ < 128) {
        fnNext(model);
        int32_t nextCur = GetModelCurrentIndex(model);
        if (nextCur == cur) break;
        cur = nextCur;
    }
    guard = 0;
    while (cur > targetIdx && guard++ < 128) {
        fnPrev(model);
        int32_t nextCur = GetModelCurrentIndex(model);
        if (nextCur == cur) break;
        cur = nextCur;
    }

    // Refresh native value text element via widget->vtable[21]
    void* wVt = nullptr;
    if (SafeReadPtr(reinterpret_cast<uintptr_t>(widget), &wVt) && wVt) {
        void* fnRefresh = nullptr;
        if (SafeReadPtr(reinterpret_cast<uintptr_t>(wVt) + kVtableSlotRefreshDisplay * sizeof(void*), &fnRefresh) && fnRefresh) {
            reinterpret_cast<FnRefreshDisplay>(fnRefresh)(widget);
        }
    }
}

bool IsComboValueControl(void* origVtable) {
    if (!origVtable || g_exeBase == 0) return false;
    void* refreshFn = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(origVtable) + kVtableSlotRefreshDisplay * sizeof(void*), &refreshFn)) {
        return false;
    }
    return reinterpret_cast<uintptr_t>(refreshFn) == (g_exeBase + kRvaComboValueRefreshDisplay);
}

bool IsComboIndexControl(void* origVtable) {
    if (!origVtable || g_exeBase == 0) return false;
    return reinterpret_cast<uintptr_t>(origVtable) == (g_exeBase + kRvaComboIndexControlVTable);
}

bool ReadLocalizedLngKeyVector(void* screen, uintptr_t vecBeginOff, uintptr_t vecEndOff,
                               size_t entryStride, int64_t expectedCount,
                               std::vector<std::string>& outLabels) {
    outLabels.clear();
    if (!screen || g_exeBase == 0 || entryStride < 8) return false;

    void* vecBegin = nullptr;
    void* vecEnd = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(screen) + vecBeginOff, &vecBegin)) return false;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(screen) + vecEndOff, &vecEnd)) return false;
    if (!vecBegin || !vecEnd || vecEnd <= vecBegin) return false;

    uintptr_t bytes = reinterpret_cast<uintptr_t>(vecEnd) - reinterpret_cast<uintptr_t>(vecBegin);
    if (bytes % entryStride != 0) return false;
    size_t count = bytes / entryStride;
    if (count == 0 || count > 128) return false;
    if (expectedCount > 0 && static_cast<size_t>(expectedCount) < count) {
        count = static_cast<size_t>(expectedCount);
    }

    auto fnGetLng = reinterpret_cast<FnGetLocalizedString>(g_exeBase + kRvaGetLocalizedString);
    outLabels.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        void* lngKeyPtr = nullptr;
        if (!SafeReadPtr(reinterpret_cast<uintptr_t>(vecBegin) + i * entryStride, &lngKeyPtr) || !lngKeyPtr) {
            return false;
        }
        const char* key = reinterpret_cast<const char*>(lngKeyPtr);
        const char* localized = fnGetLng(screen, key);
        outLabels.emplace_back((localized && localized[0]) ? localized : key);
    }
    return true;
}

bool ReadVideoComboIndexOptions(void* screen, void* widget, std::vector<std::string>& outLabels) {
    outLabels.clear();
    if (!screen || !widget || screen != g_videoScreen || g_exeBase == 0) return false;

    void* model = GetComboModel(widget);
    int64_t count = GetModelOptionCount(model);
    if (count < 2 || count > 128) return false;

    uintptr_t sAddr = reinterpret_cast<uintptr_t>(screen);
    void* slotWidget = nullptr;

    // 1. Display Device (0x3B8): formatted as 1-based monitor index ("1", "2", ...)
    if (SafeReadPtr(sAddr + kOffVideoDisplayDeviceWidget, &slotWidget) && slotWidget == widget) {
        outLabels.reserve(static_cast<size_t>(count));
        for (int64_t i = 0; i < count; ++i) {
            char buf[32] = {};
            std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(i + 1));
            outLabels.emplace_back(buf);
        }
        return true;
    }

    // 2. Resolution (0x3C8): live read-only query via native 0x4983F0 -> "%u x %u"
    if (SafeReadPtr(sAddr + kOffVideoResolutionWidget, &slotWidget) && slotWidget == widget) {
        // Before OptionsVideoScreen::Init finishes copying [0x4A8]->[0x4D8], fall back to [0x4A8]
        uint32_t activeResW = 0;
        SafeReadUInt32(sAddr + kOffVideoActiveResW, &activeResW);
        void* cfgPtr = reinterpret_cast<void*>(sAddr + (activeResW != 0 ? kOffVideoActiveCfg : kOffVideoSavedCfg));
        void* resHelper = reinterpret_cast<void*>(sAddr + kOffVideoResHelper);
        auto fnGetRes = reinterpret_cast<FnVideoGetResByIdx>(g_exeBase + kRvaVideoGetResolutionByIdx);

        outLabels.reserve(static_cast<size_t>(count));
        for (uint32_t i = 0; i < static_cast<uint32_t>(count); ++i) {
            uint32_t wh[2] = { 0, 0 };
            fnGetRes(resHelper, wh, cfgPtr, i);
            char buf[48] = {};
            std::snprintf(buf, sizeof(buf), "%u x %u", wh[0], wh[1]);
            outLabels.emplace_back(buf);
        }
        return true;
    }

    // 3. Graphics Preset (0x3F0): [screen + 0x5A8..0x5B0], stride 0x590
    if (SafeReadPtr(sAddr + kOffVideoPresetWidget, &slotWidget) && slotWidget == widget) {
        return ReadLocalizedLngKeyVector(screen, kOffVideoPresetVecBegin, kOffVideoPresetVecEnd,
                                         kVideoPresetEntryStride, count, outLabels);
    }

    // 4. First two Video Advanced rows (0x3E0 -> 0x5C8, 0x3E8 -> 0x5E8), stride 0x40
    if (SafeReadPtr(sAddr + kOffVideoAdvFirstWidget, &slotWidget) && slotWidget == widget) {
        return ReadLocalizedLngKeyVector(screen, 0x5C8, 0x5D0, kVideoAdvEntryStride, count, outLabels);
    }
    if (SafeReadPtr(sAddr + kOffVideoAdvSecondWidget, &slotWidget) && slotWidget == widget) {
        return ReadLocalizedLngKeyVector(screen, 0x5E8, 0x5F0, kVideoAdvEntryStride, count, outLabels);
    }

    // 5. Remaining 18 Video Advanced rows (0x3F8..0x480 step 8 -> 0x608..0x828 step 0x20), stride 0x40
    for (uintptr_t wOff = kOffVideoAdvTableFirstWidget; wOff <= kOffVideoAdvTableLastWidget; wOff += 8) {
        if (SafeReadPtr(sAddr + wOff, &slotWidget) && slotWidget == widget) {
            uintptr_t vecOff = 0x608 + ((wOff - kOffVideoAdvTableFirstWidget) / 8) * 0x20;
            return ReadLocalizedLngKeyVector(screen, vecOff, vecOff + 8, kVideoAdvEntryStride, count, outLabels);
        }
    }

    return false;
}

bool ReadComboValueOptions(void* widget, std::vector<std::string>& outLabels) {
    outLabels.clear();
    void* vecBegin = nullptr;
    void* vecEnd = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(widget) + kOffComboValueVecBegin, &vecBegin)) return false;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(widget) + kOffComboValueVecEnd, &vecEnd)) return false;
    if (!vecBegin || !vecEnd || vecEnd <= vecBegin) return false;

    uintptr_t bytes = reinterpret_cast<uintptr_t>(vecEnd) - reinterpret_cast<uintptr_t>(vecBegin);
    if (bytes % kComboValueOptionStride != 0) return false;
    size_t count = bytes / kComboValueOptionStride;
    if (count == 0 || count > 128) return false;

    outLabels.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        uintptr_t entryAddr = reinterpret_cast<uintptr_t>(vecBegin) + i * kComboValueOptionStride;
        char buf[256] = {};
        if (!SafeReadEngineString(reinterpret_cast<const void*>(entryAddr + 0x08), buf, sizeof(buf))) {
            return false;
        }
        outLabels.emplace_back(buf);
    }
    return true;
}

bool EqualsCaseInsensitive(const std::string& a, const char* b) {
    if (!b || !b[0]) return false;
    if (a.size() != std::strlen(b)) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        char ca = a[i];
        char cb = b[i];
        if (ca >= 'A' && ca <= 'Z') ca = static_cast<char>(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = static_cast<char>(cb - 'A' + 'a');
        if (ca != cb) return false;
    }
    return true;
}

bool DetectBooleanPair(void* screen, const std::vector<std::string>& labels) {
    if (labels.size() != 2 || !screen || g_exeBase == 0) return false;
    auto fnGetLng = reinterpret_cast<FnGetLocalizedString>(g_exeBase + kRvaGetLocalizedString);

    struct PairKeys { const char* offKey; const char* onKey; };
    constexpr PairKeys kBoolPairs[] = {
        { "lng_options_disabled", "lng_options_enabled" },
        { "lng_off",              "lng_on" },
        { "lng_no",               "lng_yes" },
    };

    for (const auto& pair : kBoolPairs) {
        const char* offStr = fnGetLng(screen, pair.offKey);
        const char* onStr  = fnGetLng(screen, pair.onKey);
        if (offStr && onStr && offStr[0] && onStr[0]) {
            if (EqualsCaseInsensitive(labels[0], offStr) && EqualsCaseInsensitive(labels[1], onStr)) {
                return true;
            }
        }
    }

    // English fallback
    if ((EqualsCaseInsensitive(labels[0], "Disabled") && EqualsCaseInsensitive(labels[1], "Enabled")) ||
        (EqualsCaseInsensitive(labels[0], "Off")      && EqualsCaseInsensitive(labels[1], "On")) ||
        (EqualsCaseInsensitive(labels[0], "No")       && EqualsCaseInsensitive(labels[1], "Yes"))) {
        return true;
    }
    return false;
}

// ---- Native Floating Dropdown Pool ----

void RefreshDropdownItemLabels() {
    if (!g_dd.isOpen) return;
    int total = static_cast<int>(g_dd.options.size());
    int vis = g_dd.visibleCount;
    int activeSlot = -1;
    for (int slot = 0; slot < vis; ++slot) {
        int optIdx = g_dd.scrollOffset + slot;
        if (optIdx < 0 || optIdx >= total) continue;

        if (optIdx == g_dd.currentIdx) {
            activeSlot = slot;
        }

        if (g_dd.itemLabelTextElems[slot]) {
            SetTextElementText(g_dd.itemLabelTextElems[slot], g_dd.options[optIdx].c_str());
        }
    }

    if (activeSlot >= 0) {
        float itemY = g_dd.panelY + kDropdownPad + static_cast<float>(activeSlot) * kDropdownItemH;
        SetSolidRectPos(g_dd.activeBarRect, g_dd.panelX + 5.0f, itemY + 11.0f);
        SetSolidRectVisible(g_dd.activeBarRect, true);
    } else {
        SetSolidRectVisible(g_dd.activeBarRect, false);
    }

    // Proportional scrollbar on the right edge when list overflows visible slots (total > vis)
    if (total > vis && vis > 0) {
        float trackX = g_dd.panelX + kDropdownScrollBarXOffset;
        float trackY = g_dd.panelY + kDropdownPad + 4.0f;
        float trackH = static_cast<float>(vis) * kDropdownItemH - 8.0f;
        float thumbH = std::max(32.0f, trackH * (static_cast<float>(vis) / static_cast<float>(total)));
        int maxScroll = std::max(1, total - vis);
        float frac = std::clamp(static_cast<float>(g_dd.scrollOffset) / static_cast<float>(maxScroll), 0.0f, 1.0f);
        float thumbY = trackY + frac * (trackH - thumbH);

        g_dd.scrollTrackY = trackY;
        g_dd.scrollTrackH = trackH;
        g_dd.scrollThumbY = thumbY;
        g_dd.scrollThumbH = thumbH;

        SetSolidRectPos(g_dd.scrollTrackRect, trackX, trackY);
        SetSolidRectSize(g_dd.scrollTrackRect, kDropdownScrollBarW, trackH);
        SetSolidRectVisible(g_dd.scrollTrackRect, true);

        SetSolidRectPos(g_dd.scrollThumbRect, trackX, thumbY);
        SetSolidRectSize(g_dd.scrollThumbRect, kDropdownScrollBarW, thumbH);
        SetSolidRectVisible(g_dd.scrollThumbRect, true);
    } else {
        g_dd.scrollTrackH = 0.0f;
        g_dd.scrollThumbH = 0.0f;
        SetSolidRectVisible(g_dd.scrollTrackRect, false);
        SetSolidRectVisible(g_dd.scrollThumbRect, false);
    }
}

void SyncScrollbarThumbColour(bool dragging) {
    int8_t state = dragging ? 1 : 0;
    if (state == g_dd.lastScrollThumbState) return;
    g_dd.lastScrollThumbState = state;
    uint32_t col = dragging ? kColScrollThumbDrag : kColScrollThumbReleased;
    SetSolidRectColour(g_dd.scrollThumbRect, col);
}

void CloseDropdownInternal(bool restoreFocusToCombo) {
    if (!g_dd.isOpen) return;

    ComboRecord* closedCombo = g_dd.activeCombo;
    g_dd.isOpen = false;
    g_dd.activeCombo = nullptr;
    g_dd.pendingFocusSync = false;
    g_dd.draggingScrollbar = false;
    g_dd.suppressClickAfterDragFrames = 0;
    g_dd.lastScrollThumbState = -1;

    SetAllDropdownItemsAcceptCursorClick(true);
    SetSolidRectVisible(g_dd.scrimRect, false);
    SetSolidRectVisible(g_dd.borderRect, false);
    SetSolidRectVisible(g_dd.bgRect, false);
    SetSolidRectVisible(g_dd.activeBarRect, false);
    SetSolidRectVisible(g_dd.scrollTrackRect, false);
    SetSolidRectVisible(g_dd.scrollThumbRect, false);
    for (int i = 0; i < kMaxDropdownItems; ++i) {
        g_dd.itemShineVisible[i] = true; // force hide & margin reset
        SetDropdownSlotShineVisible(i, false);
        if (g_dd.itemElems[i]) {
            SetElemVisible(g_dd.itemElems[i], false);
            SetElemEnabled(g_dd.itemElems[i], false);
        }
    }

    if (g_dd.tabElem) {
        SetElemEnabled(g_dd.tabElem, true);
    }

    if (restoreFocusToCombo && closedCombo && closedCombo->widget) {
        g_dd.pendingRestoreComboFocus = true;
        g_dd.pendingRestoreComboWidget = closedCombo->widget;
    }

    LogInfo("[ComboUI] Closed floating dropdown.");
}

void Hook_OnDropdownItemClicked(void* capture) {
    if (!g_dd.isOpen || !g_dd.activeCombo || !capture) return;
    // Ignore the release of the Enter/Click press that opened the dropdown, or release right after scrollbar drag!
    if (g_dd.waitReleaseBeforeClick || g_dd.openFrameGuard > 0 ||
        g_dd.draggingScrollbar || g_dd.suppressClickAfterDragFrames > 0) {
        return;
    }
    int slot = static_cast<int>(*reinterpret_cast<const uint64_t*>(capture));
    if (slot < 0 || slot >= g_dd.visibleCount) return;

    int targetIdx = g_dd.scrollOffset + slot;
    if (targetIdx >= 0 && targetIdx < static_cast<int>(g_dd.options.size())) {
        void* widget = g_dd.activeCombo->widget;
        bool isIndexCtrl = g_dd.activeCombo->isComboIndexControl;
        LogInfo("[ComboUI] Dropdown selected [%d] \"%s\"", targetIdx, g_dd.options[targetIdx].c_str());
        StepModelToIndex(widget, targetIdx, isIndexCtrl);
    }

    CloseDropdownInternal(true);
}

// Native FocusNode::onNavigate handler registered on every dropdown item button via 0x1408DECC0.
// Runs inside FocusManager::Update (0x140905227) BEFORE spatial navigation; returning 1 consumes
// the directional input (with full native key/D-pad hold-repeat!) and prevents FocusManager from
// double-stepping or escaping the dropdown.
uint8_t Hook_OnDropdownItemNavigate(void* capture, const int32_t* pDirX, const int32_t* pDirY) {
    if (!g_dd.isOpen || !capture) return 0;

    int32_t dirY = pDirY ? *pDirY : 0;
    (void)pDirX;

    // Consume Left/Right so focus stays trapped inside the open dropdown
    if (dirY == 0) {
        return 1;
    }

    int total = static_cast<int>(g_dd.options.size());
    int vis = g_dd.visibleCount;
    if (vis <= 0 || total <= 0) return 1;

    int slot = static_cast<int>(*reinterpret_cast<const uint64_t*>(capture));
    int curSlot = g_dd.pendingFocusSync ? g_dd.pendingFocusSlot : slot;
    curSlot = std::clamp(curSlot, 0, vis - 1);
    int maxScroll = std::max(0, total - vis);

    if (dirY < 0) { // Up
        if (curSlot > 0) {
            int nextSlot = curSlot - 1;
            g_dd.pendingFocusSync = true;
            g_dd.pendingFocusSlot = nextSlot;
            g_dd.lastFocusedSlot = nextSlot;
        } else if (g_dd.scrollOffset > 0) {
            --g_dd.scrollOffset;
            RefreshDropdownItemLabels();
        } else if (total > 1) {
            // Wrap from first item to last item
            g_dd.scrollOffset = maxScroll;
            RefreshDropdownItemLabels();
            int nextSlot = vis - 1;
            g_dd.pendingFocusSync = true;
            g_dd.pendingFocusSlot = nextSlot;
            g_dd.lastFocusedSlot = nextSlot;
        }
    } else if (dirY > 0) { // Down
        if (curSlot + 1 < vis) {
            int nextSlot = curSlot + 1;
            g_dd.pendingFocusSync = true;
            g_dd.pendingFocusSlot = nextSlot;
            g_dd.lastFocusedSlot = nextSlot;
        } else if (g_dd.scrollOffset < maxScroll) {
            ++g_dd.scrollOffset;
            RefreshDropdownItemLabels();
        } else if (total > 1) {
            // Wrap from last item to first item
            g_dd.scrollOffset = 0;
            RefreshDropdownItemLabels();
            g_dd.pendingFocusSync = true;
            g_dd.pendingFocusSlot = 0;
            g_dd.lastFocusedSlot = 0;
        }
    }

    return 1;
}

void* Hook_DropdownItem0Dtor(void* btn, uint32_t flags) {
    void* origVt = g_dd.item0OrigVtable;
    if (origVt) {
        SafeWritePtr(reinterpret_cast<uintptr_t>(btn), origVt);
        g_dd.item0OrigVtable = nullptr;
        void* origDtor = nullptr;
        if (SafeReadPtr(reinterpret_cast<uintptr_t>(origVt) + kVtableSlotDtor * sizeof(void*), &origDtor) && origDtor) {
            return reinterpret_cast<FnControlDtor>(origDtor)(btn, flags);
        }
    }
    return btn;
}

void Hook_DropdownItem0Update(void* btn, float dt, void* inputCtx) {
    // Pre-gate ButtonControl's acceptsCursorClick (+0x1E4) BEFORE itemButtons[0..vis-1] run Update
    // so clicking the scrollbar handle/track or clicking outside the dropdown NEVER triggers
    // ButtonControl's 'pressed' state or 'Play_ui_confirm' sound on the focused option!
    int total = static_cast<int>(g_dd.options.size());
    int vis = g_dd.visibleCount;
    bool scrollable = (g_dd.isOpen && vis > 0 && total > vis);
    float curX = -1.0f, curY = -1.0f;
    bool hasCursor = (g_dd.isOpen && inputCtx) ? GetCursorUiPos(inputCtx, &curX, &curY) : false;
    bool inScrollGutter = scrollable && hasCursor &&
                          (curX >= g_dd.panelX + kDropdownScrollGutterOffset) &&
                          (curX <= g_dd.panelX + kDropdownWidth + 4.0f) &&
                          (curY >= g_dd.panelY) &&
                          (curY <= g_dd.panelY + g_dd.panelH);

    bool anyHovered = false;
    if (g_dd.isOpen && inputCtx) {
        auto fnIsHovered = reinterpret_cast<FnInputIsFocused>(g_exeBase + kRvaInputIsHovered);
        for (int i = 0; i < vis; ++i) {
            void* itemBtn = g_dd.itemButtons[i];
            if (!itemBtn) continue;
            void* focusPtr = nullptr;
            if (SafeReadPtr(reinterpret_cast<uintptr_t>(itemBtn) + kOffControlFocusPtr, &focusPtr) && focusPtr) {
                if (fnIsHovered(focusPtr, itemBtn) != 0) {
                    anyHovered = true;
                    break;
                }
            }
        }
        bool allowItemClick = anyHovered && !inScrollGutter && !g_dd.draggingScrollbar &&
                              !g_dd.waitReleaseBeforeClick && g_dd.openFrameGuard == 0 &&
                              g_dd.suppressClickAfterDragFrames == 0;
        SetAllDropdownItemsAcceptCursorClick(allowItemClick);
    }

    // Call original ButtonControl::Update first
    if (g_dd.item0OrigVtable) {
        void* origUpdate = nullptr;
        if (SafeReadPtr(reinterpret_cast<uintptr_t>(g_dd.item0OrigVtable) + kVtableSlotUpdate * sizeof(void*), &origUpdate) && origUpdate) {
            reinterpret_cast<FnControlUpdate>(origUpdate)(btn, dt, inputCtx);
        }
    }

    if (!inputCtx) return;

    auto fnSetFocus    = reinterpret_cast<FnFocusSetFocus>(g_exeBase + kRvaFocusSetFocus);
    auto fnIsFocused   = reinterpret_cast<FnInputIsFocused>(g_exeBase + kRvaInputIsFocused);
    auto fnJustPressed = reinterpret_cast<FnInputCheckAction>(g_exeBase + kRvaInputIsActionJustPressed);

    // Deferred focus restoration back to the combo row right after closing
    if (g_dd.pendingRestoreComboFocus) {
        g_dd.pendingRestoreComboFocus = false;
        void* target = g_dd.pendingRestoreComboWidget;
        g_dd.pendingRestoreComboWidget = nullptr;
        if (target && g_comboMap.find(target) != g_comboMap.end()) {
            fnSetFocus(inputCtx, target);
        }
        return;
    }

    const auto* actSelect     = reinterpret_cast<const HashedString*>(g_exeBase + kRvaActionSelect);
    const auto* actClick      = reinterpret_cast<const HashedString*>(g_exeBase + kRvaActionCursorClick);
    const auto* actBack       = reinterpret_cast<const HashedString*>(g_exeBase + kRvaActionBack);
    const auto* actScrollUp   = reinterpret_cast<const HashedString*>(g_exeBase + kRvaActionScrollUp);
    const auto* actScrollDown = reinterpret_cast<const HashedString*>(g_exeBase + kRvaActionScrollDown);

    if (!g_dd.isOpen) {
        if (g_dd.backSuppressFrames > 0) {
            auto fnHeld = reinterpret_cast<FnInputCheckAction>(g_exeBase + kRvaInputCheckActionHeld);
            bool held = (fnHeld(inputCtx, actBack, btn) != 0) ||
                        (fnHeld(inputCtx, actClick, btn) != 0);
            if (!held) {
                --g_dd.backSuppressFrames;
            }
        }
        return;
    }

    if (g_dd.pendingFocusSync) {
        g_dd.pendingFocusSync = false;
        int slot = std::clamp(g_dd.pendingFocusSlot, 0, std::max(0, vis - 1));
        if (g_dd.itemButtons[slot]) {
            fnSetFocus(inputCtx, g_dd.itemButtons[slot]);
        }
    }

    // Track focused slot and restrict smart_button_990x48's idle_anim_light shine STRICTLY
    // to the currently focused option so it never lingers on an unfocused pooled slot.
    int focusedSlot = -1;
    for (int i = 0; i < vis; ++i) {
        void* itemBtn = g_dd.itemButtons[i];
        if (itemBtn && fnIsFocused(inputCtx, itemBtn) != 0) {
            focusedSlot = i;
        }
    }
    if (focusedSlot >= 0) {
        g_dd.lastFocusedSlot = focusedSlot;
    }
    for (int i = 0; i < vis; ++i) {
        SetDropdownSlotShineVisible(i, (i == focusedSlot) && !g_dd.draggingScrollbar);
    }

    // Wait until the Enter/A/Click key that opened the dropdown has been released (+ 2 frames)
    // so ButtonControl's release-triggered onClick does NOT immediately close the dropdown.
    auto fnHeld = reinterpret_cast<FnInputCheckAction>(g_exeBase + kRvaInputCheckActionHeld);
    if (g_dd.waitReleaseBeforeClick) {
        bool stillHeld = (fnHeld(inputCtx, actSelect, btn) != 0) ||
                         (fnHeld(inputCtx, actClick, btn) != 0);
        if (stillHeld) {
            g_dd.openFrameGuard = 2;
            return;
        }
        if (g_dd.openFrameGuard > 0) {
            --g_dd.openFrameGuard;
            return;
        }
        g_dd.waitReleaseBeforeClick = false;
        return;
    }

    if (g_dd.openFrameGuard > 0) {
        --g_dd.openFrameGuard;
        return;
    }
    if (g_dd.suppressClickAfterDragFrames > 0) {
        --g_dd.suppressClickAfterDragFrames;
    }

    int maxScroll = std::max(0, total - vis);

    // Interactive mouse scrollbar (click track to jump, grab & drag thumb smoothly)
    bool clickHeld = (fnHeld(inputCtx, actClick, btn) != 0);
    bool clickJustPressed = (fnJustPressed(inputCtx, actClick, btn) != 0);

    if (scrollable) {
        if (!g_dd.draggingScrollbar && inScrollGutter && clickJustPressed) {
            g_dd.draggingScrollbar = true;
            if (curY >= g_dd.scrollThumbY && curY <= g_dd.scrollThumbY + g_dd.scrollThumbH) {
                // Grabbed the thumb directly: preserve grab point for zero-jump drag
                g_dd.dragGrabOffsetY = curY - g_dd.scrollThumbY;
            } else {
                // Clicked the track above/below thumb: jump thumb center straight to cursor
                g_dd.dragGrabOffsetY = g_dd.scrollThumbH * 0.5f;
            }
        }

        if (g_dd.draggingScrollbar) {
            if (!clickHeld) {
                g_dd.draggingScrollbar = false;
                g_dd.suppressClickAfterDragFrames = 3;
            } else if (hasCursor && g_dd.scrollTrackH > g_dd.scrollThumbH) {
                float avail = g_dd.scrollTrackH - g_dd.scrollThumbH;
                float newThumbY = std::clamp(curY - g_dd.dragGrabOffsetY, g_dd.scrollTrackY, g_dd.scrollTrackY + avail);
                float frac = (avail > 0.01f) ? ((newThumbY - g_dd.scrollTrackY) / avail) : 0.0f;
                int newOff = std::clamp(static_cast<int>(frac * static_cast<float>(maxScroll) + 0.5f), 0, maxScroll);
                if (newOff != g_dd.scrollOffset) {
                    g_dd.scrollOffset = newOff;
                    RefreshDropdownItemLabels();
                }
            }
        }

        // Scroll handle is GRID blue while holding down and crisp white when released.
        SyncScrollbarThumbColour(g_dd.draggingScrollbar);
    }

    // Outside click dismissal: cursor_click fired outside both item rows and scrollbar gutter.
    // Note: Esc / B dismissal is intentionally handled ONLY in screen OnBack -> HandleOptionsComboBackPressed
    // so closing the dropdown never races ahead of OnBack and exits the Options screen!
    if (!anyHovered && !inScrollGutter && !g_dd.draggingScrollbar && clickJustPressed) {
        g_dd.backSuppressFrames = 8; // swallow trailing OnBack if user clicked the footer Back button
        CloseDropdownInternal(true);
        return;
    }

    // Mouse wheel (0xAD280 Down / 0xACEC0 Up) + gamepad right-stick (0x8F63E0 float axis) scrolling!
    if (scrollable && !g_dd.draggingScrollbar) {
        auto fnWheelUp   = reinterpret_cast<FnInputGetWheelTicks>(g_exeBase + kRvaInputGetWheelUp);
        auto fnWheelDown = reinterpret_cast<FnInputGetWheelTicks>(g_exeBase + kRvaInputGetWheelDown);
        int wheelDelta = fnWheelDown(inputCtx) - fnWheelUp(inputCtx);
        if (wheelDelta != 0) {
            int newOff = std::clamp(g_dd.scrollOffset + wheelDelta, 0, maxScroll);
            if (newOff != g_dd.scrollOffset) {
                g_dd.scrollOffset = newOff;
                RefreshDropdownItemLabels();
            }
        } else {
            float safeDt = std::clamp(dt, 0.0f, 0.1f);
            if (g_dd.wheelCooldown > 0.0f) {
                g_dd.wheelCooldown = std::max(0.0f, g_dd.wheelCooldown - safeDt);
            }
            auto fnGetAxis = reinterpret_cast<FnInputGetAxis>(g_exeBase + kRvaInputGetActionAxis);
            float upVal   = fnGetAxis(inputCtx, actScrollUp, btn);
            float downVal = fnGetAxis(inputCtx, actScrollDown, btn);
            if (g_dd.wheelCooldown <= 0.0f) {
                if (upVal > 0.25f && g_dd.scrollOffset > 0) {
                    --g_dd.scrollOffset;
                    g_dd.wheelCooldown = 0.07f;
                    RefreshDropdownItemLabels();
                } else if (downVal > 0.25f && g_dd.scrollOffset < maxScroll) {
                    ++g_dd.scrollOffset;
                    g_dd.wheelCooldown = 0.07f;
                    RefreshDropdownItemLabels();
                }
            }
        }
    }
}

bool EnsureDropdownPoolCreated(void* screen) {
    if (g_dd.poolCreated && g_dd.screen == screen) {
        return true;
    }
    if (!screen || g_exeBase == 0) return false;

    void* rootElem = GetControlRootElement(screen);
    if (!rootElem) {
        LogWarn("[ComboUI] Failed to get screen root element for dropdown pool.");
        return false;
    }

    g_dd.screen = screen;
    g_dd.screenRoot = rootElem;
    g_dd.tabElem = FindElementByPath(screen, "tab_element");

    // 1. Subtle dim scrim behind dropdown (non-focusable)
    g_dd.scrimRect = CreateSolidRect(rootElem, "glmod_dd_scrim", 0.0f, 0.0f, 1920.0f, 1080.0f, kColDropdownScrim);
    SetSolidRectVisible(g_dd.scrimRect, false);
    SetSolidRectEnabled(g_dd.scrimRect, false);

    // 2. Bordered dropdown frame rects
    g_dd.borderRect = CreateSolidRect(rootElem, "glmod_dd_border", 0.0f, 0.0f, kDropdownWidth + kDropdownBorder * 2.0f, 100.0f, kColDropdownBorder);
    g_dd.bgRect     = CreateSolidRect(rootElem, "glmod_dd_bg",     0.0f, 0.0f, kDropdownWidth, 100.0f, kColDropdownBg);
    SetSolidRectVisible(g_dd.borderRect, false);
    SetSolidRectEnabled(g_dd.borderRect, false);
    SetSolidRectVisible(g_dd.bgRect, false);
    SetSolidRectEnabled(g_dd.bgRect, false);

    // 3. Create reusable pool of native smart_button_990x48 items (exact Options menu look & feel)
    auto fnCreateBtn = reinterpret_cast<FnCreateButtonWidget>(g_exeBase + kRvaCreateButtonWidget);
    for (int i = 0; i < kMaxDropdownItems; ++i) {
        char elemId[32] = {};
        std::snprintf(elemId, sizeof(elemId), "glmod_dd_item_%d", i);

        void* elem = InstantiateTemplateInto(rootElem, "smart_button_990x48", elemId);
        if (!elem) {
            LogWarn("[ComboUI] Failed to instantiate smart_button_990x48 for slot %d", i);
            return false;
        }

        ResizeSmartButtonWidth(elem, kDropdownItemW, kDropdownItemW - 4.0f);
        SetElemSize(elem, kDropdownItemW, kDropdownItemH);

        CmuiFunc onClick{};
        onClick.vtable = &g_dropdownItemClickVtable;
        onClick.capture[0] = static_cast<uint64_t>(i);

        void* btn = fnCreateBtn(screen, screen, elemId, "", &onClick, 0);
        if (!btn) {
            LogWarn("[ComboUI] CreateButtonWidget failed for dropdown slot %d", i);
            return false;
        }

        // Register native Options menu hover audio/anim callback (play_hover_on via vtable[18])
        // and native FocusNode::SetOnNavigate handler (0x1408DECC0) for clean Up/Down/Wrap navigation
        void* btnVt = nullptr;
        if (SafeReadPtr(reinterpret_cast<uintptr_t>(btn), &btnVt) && btnVt) {
            void* fnSetHover = nullptr;
            if (SafeReadPtr(reinterpret_cast<uintptr_t>(btnVt) + 18 * sizeof(void*), &fnSetHover) && fnSetHover) {
                CmuiFunc hoverCb{};
                hoverCb.vtable = &g_dropdownHoverAnimVtable;
                hoverCb.capture[0] = reinterpret_cast<uint64_t>(screen);
                reinterpret_cast<FnSetHoverCallback>(fnSetHover)(btn, &hoverCb);
            }
            void* fnGetFocusNode = nullptr;
            if (SafeReadPtr(reinterpret_cast<uintptr_t>(btnVt) + kVtableSlotGetFocusNode * sizeof(void*), &fnGetFocusNode) && fnGetFocusNode) {
                void* focusNode = reinterpret_cast<FnGetFocusNode>(fnGetFocusNode)(btn);
                if (focusNode) {
                    CmuiFunc navCb{};
                    navCb.vtable = &g_dropdownItemNavVtable;
                    navCb.capture[0] = static_cast<uint64_t>(i);
                    reinterpret_cast<FnSetOnNavigate>(g_exeBase + kRvaFocusNodeSetOnNavigate)(focusNode, &navCb);
                }
            }
        }

        void* labelText = FindChildElement(elem, "label");
        if (labelText) {
            reinterpret_cast<FnUiSetFloat>(g_exeBase + kRvaUiSetWidth)(labelText, kDropdownItemW - 24.0f);
            reinterpret_cast<FnUiSetMargin>(g_exeBase + kRvaUiSetMargin)(labelText, kMarginLeft, 14.0f);
        }

        SetElemVisible(elem, false);
        SetElemEnabled(elem, false);

        g_dd.itemElems[i] = elem;
        g_dd.itemButtons[i] = btn;
        g_dd.itemLabelTextElems[i] = labelText;
        FindSmartButtonShineElements(elem, g_dd.itemShineContainers[i], g_dd.itemShineRects[i]);
        g_dd.itemShineVisible[i] = true; // force initial hide
        SetDropdownSlotShineVisible(i, false);
    }

    // 4. Active-selection vertical GRID-blue accent bar + proportional scrollbar (rendered on top of item buttons)
    g_dd.activeBarRect = CreateSolidRect(rootElem, "glmod_dd_activebar", 0.0f, 0.0f, 3.0f, 26.0f, kColDropdownActiveBar);
    SetSolidRectVisible(g_dd.activeBarRect, false);
    SetSolidRectEnabled(g_dd.activeBarRect, false);

    g_dd.scrollTrackRect = CreateSolidRect(rootElem, "glmod_dd_sb_track", 0.0f, 0.0f, kDropdownScrollBarW, 100.0f, kColScrollTrack);
    SetSolidRectVisible(g_dd.scrollTrackRect, false);
    SetSolidRectEnabled(g_dd.scrollTrackRect, false);

    g_dd.scrollThumbRect = CreateSolidRect(rootElem, "glmod_dd_sb_thumb", 0.0f, 0.0f, kDropdownScrollBarW, 36.0f, kColScrollThumbReleased);
    SetSolidRectVisible(g_dd.scrollThumbRect, false);
    SetSolidRectEnabled(g_dd.scrollThumbRect, false);

    // Hook itemButtons[0] Update + Dtor via cloned heap vtable so dropdown manager ticks every frame
    if (g_dd.itemButtons[0]) {
        void* origVt = nullptr;
        if (SafeReadPtr(reinterpret_cast<uintptr_t>(g_dd.itemButtons[0]), &origVt) && origVt) {
            void* origUpdateFn = nullptr;
            if (SafeReadPtr(reinterpret_cast<uintptr_t>(origVt) + kVtableSlotUpdate * sizeof(void*), &origUpdateFn) &&
                reinterpret_cast<uintptr_t>(origUpdateFn) == (g_exeBase + kRvaButtonControlUpdate)) {
                g_dd.itemButtonHasCursorClickFlag = true;
            }
            if (SafeCloneVtable(origVt, g_dd.item0ClonedVtable, kButtonVtableSlotCount)) {
                g_dd.item0OrigVtable = origVt;
                g_dd.item0ClonedVtable[kVtableSlotDtor]   = reinterpret_cast<void*>(&Hook_DropdownItem0Dtor);
                g_dd.item0ClonedVtable[kVtableSlotUpdate] = reinterpret_cast<void*>(&Hook_DropdownItem0Update);
                SafeWritePtr(reinterpret_cast<uintptr_t>(g_dd.itemButtons[0]), g_dd.item0ClonedVtable);
            }
        }
    }

    g_dd.poolCreated = true;
    LogInfo("[ComboUI] Created native floating dropdown pool (%d items) on screen %p.", kMaxDropdownItems, screen);
    return true;
}

void OpenDropdownForCombo(ComboRecord* rec, void* inputCtx) {
    if (!rec || !rec->widget || !rec->screen || !rec->rowElem) return;
    CancelSliderTextInput();

    std::vector<std::string> options;
    bool ok = false;
    if (rec->isComboValueControl) {
        ok = ReadComboValueOptions(rec->widget, options);
    } else if (rec->isComboIndexControl) {
        ok = ReadVideoComboIndexOptions(rec->screen, rec->widget, options);
    }
    if (!ok || options.size() < 2) {
        return;
    }

    if (!EnsureDropdownPoolCreated(rec->screen)) {
        return;
    }

    void* model = GetComboModel(rec->widget);
    int32_t curIdx = GetModelCurrentIndex(model);
    if (curIdx < 0 || curIdx >= static_cast<int32_t>(options.size())) {
        curIdx = 0;
    }

    int total = static_cast<int>(options.size());
    int vis = std::min(total, kMaxDropdownItems);
    int scrollOff = 0;
    if (total > kMaxDropdownItems) {
        scrollOff = std::clamp(curIdx - vis / 2, 0, total - vis);
    }

    // Anchor dropdown right below the value column of the clicked row (flip upward near bottom).
    // [rowElem + 0x2D8] stores exact computed layout rect (x, y, w, h) in 1920x1080 UI space.
    float rowX = 110.0f;
    float rowY = 260.0f;
    float rowW = 998.0f;
    float rowH = 48.0f;
    float rx = 0.0f, ry = 0.0f, rw = 0.0f, rh = 0.0f;
    if (SafeReadFloat(reinterpret_cast<uintptr_t>(rec->rowElem) + kOffElemScreenRect + 0,  &rx) &&
        SafeReadFloat(reinterpret_cast<uintptr_t>(rec->rowElem) + kOffElemScreenRect + 4,  &ry) &&
        SafeReadFloat(reinterpret_cast<uintptr_t>(rec->rowElem) + kOffElemScreenRect + 8,  &rw) &&
        SafeReadFloat(reinterpret_cast<uintptr_t>(rec->rowElem) + kOffElemScreenRect + 12, &rh) &&
        rw > 10.0f && rh > 10.0f) {
        rowX = rx;
        rowY = ry;
        rowW = rw;
        rowH = rh;
    }

    float panelH = static_cast<float>(vis) * kDropdownItemH + kDropdownPad * 2.0f;
    float panelX = rowX + 548.0f;
    if (panelX + kDropdownWidth > 1880.0f) {
        panelX = 1880.0f - kDropdownWidth;
    }
    if (panelX < 40.0f) {
        panelX = 40.0f;
    }

    float panelY = rowY + rowH - 2.0f;
    if (panelY + panelH > kDropdownMaxBottomY) {
        // Flip upward above the row
        panelY = rowY - panelH - 2.0f;
    }
    if (panelY < kDropdownMinTopY) {
        panelY = kDropdownMinTopY;
    }

    // Position and show backdrop + bordered panel + item buttons
    SetSolidRectVisible(g_dd.scrimRect, true);

    SetSolidRectPos(g_dd.borderRect, panelX - kDropdownBorder, panelY - kDropdownBorder);
    SetSolidRectSize(g_dd.borderRect, kDropdownWidth + kDropdownBorder * 2.0f, panelH + kDropdownBorder * 2.0f);
    SetSolidRectVisible(g_dd.borderRect, true);

    SetSolidRectPos(g_dd.bgRect, panelX, panelY);
    SetSolidRectSize(g_dd.bgRect, kDropdownWidth, panelH);
    SetSolidRectVisible(g_dd.bgRect, true);

    const bool scrollable = (total > vis);
    const float itemW = scrollable ? kDropdownItemWScroll : kDropdownItemW;
    const float itemX = panelX + 2.0f;

    for (int i = 0; i < kMaxDropdownItems; ++i) {
        bool show = (i < vis);
        g_dd.itemShineVisible[i] = true; // force clean hide & margin reset on reopen
        SetDropdownSlotShineVisible(i, false);
        if (g_dd.itemElems[i]) {
            if (show) {
                ResizeSmartButtonWidth(g_dd.itemElems[i], itemW, itemW - 4.0f);
                SetElemSize(g_dd.itemElems[i], itemW, kDropdownItemH);
                if (!g_dd.itemLabelTextElems[i]) {
                    g_dd.itemLabelTextElems[i] = FindChildElement(g_dd.itemElems[i], "label");
                }
                if (g_dd.itemLabelTextElems[i]) {
                    float labelW = itemW - 24.0f;
                    reinterpret_cast<FnUiSetFloat>(g_exeBase + kRvaUiSetWidth)(g_dd.itemLabelTextElems[i], labelW);
                    reinterpret_cast<FnUiSetMargin>(g_exeBase + kRvaUiSetMargin)(g_dd.itemLabelTextElems[i], kMarginLeft, 14.0f);
                }
                float itemY = panelY + kDropdownPad + static_cast<float>(i) * kDropdownItemH;
                SetElemPos(g_dd.itemElems[i], itemX, itemY);
            }
            SetElemVisible(g_dd.itemElems[i], show);
            SetElemEnabled(g_dd.itemElems[i], show);
        }
    }

    g_dd.isOpen = true;
    g_dd.waitReleaseBeforeClick = true; // wait until opening Enter/Click is released before accepting selection!
    g_dd.openFrameGuard = 2;
    g_dd.suppressClickAfterDragFrames = 0;
    g_dd.wheelCooldown = 0.0f;
    g_dd.draggingScrollbar = false;
    g_dd.lastScrollThumbState = -1;
    g_dd.panelX = panelX;
    g_dd.panelY = panelY;
    g_dd.panelH = panelH;
    g_dd.activeCombo = rec;
    g_dd.options = std::move(options);
    g_dd.currentIdx = curIdx;
    g_dd.scrollOffset = scrollOff;
    g_dd.visibleCount = vis;
    g_dd.lastFocusedSlot = std::clamp(curIdx - scrollOff, 0, vis - 1);
    g_dd.pendingRestoreComboFocus = false;
    g_dd.pendingRestoreComboWidget = nullptr;

    RefreshDropdownItemLabels();
    if (scrollable) {
        SyncScrollbarThumbColour(false);
    }

    // Lock underlying tab controls so Up/Down/Tab/Click stay trapped in the dropdown
    if (g_dd.tabElem) {
        SetElemEnabled(g_dd.tabElem, false);
    }

    int focusSlot = std::clamp(curIdx - scrollOff, 0, vis - 1);
    g_dd.pendingFocusSync = true;
    g_dd.pendingFocusSlot = focusSlot;
    if (inputCtx && g_dd.itemButtons[focusSlot]) {
        reinterpret_cast<FnFocusSetFocus>(g_exeBase + kRvaFocusSetFocus)(inputCtx, g_dd.itemButtons[focusSlot]);
    }

    LogInfo("[ComboUI] Opened floating dropdown (options=%d, cur=%d, pos=%.0f,%.0f)",
            total, curIdx, panelX, panelY);
}

// ---- Switch + Label & Chevron visual sync ----

void SyncSwitchVisuals(ComboRecord* rec) {
    if (!rec || rec->kind != ComboKind::Switch2) return;
    if (!rec->switchTrack.wrapper || !rec->switchThumb.wrapper) return;

    bool trackReady = EnsureSolidRectResolved(rec->switchTrack);
    bool thumbReady = EnsureSolidRectResolved(rec->switchThumb);
    if (!trackReady || !thumbReady) return;

    void* model = GetComboModel(rec->widget);
    int32_t idx = GetModelCurrentIndex(model);
    if (idx < 0) idx = 0;
    int8_t enabled = IsElemEnabled(rec->rowElem) ? 1 : 0;

    if (idx == rec->lastRenderedIdx && enabled == rec->lastRenderedEnabled) {
        return;
    }
    rec->lastRenderedIdx = idx;
    rec->lastRenderedEnabled = enabled;

    bool isOn = (idx != 0);
    uint32_t trackCol = kColSwitchTrackDisabled;
    uint32_t thumbCol = kColSwitchThumbDisabled;

    if (enabled) {
        if (rec->isBooleanPair) {
            trackCol = isOn ? kColSwitchTrackOn : kColSwitchTrackOff;
        } else {
            trackCol = kColSwitchTrackNeutral;
        }
        thumbCol = isOn ? kColSwitchThumbOn : kColSwitchThumbOff;
    }

    SetSolidRectColour(rec->switchTrack, trackCol);
    SetSolidRectColour(rec->switchThumb, thumbCol);
    SetSolidRectPos(rec->switchThumb, isOn ? kSwitchThumbOnX : kSwitchThumbOffX, kSwitchThumbY);
}

void SyncChevronVisuals(ComboRecord* rec, bool focused) {
    if (!rec || rec->kind != ComboKind::DropdownMulti) return;
    bool allReady = true;
    for (auto& bar : rec->chevronBars) {
        if (!EnsureSolidRectResolved(bar)) allReady = false;
    }
    if (!allReady) return;

    bool enabled = IsElemEnabled(rec->rowElem);
    int8_t state = !enabled ? 0 : (focused ? 2 : 1);
    if (state == rec->lastChevronState) return;
    rec->lastChevronState = state;

    uint32_t col = (state == 0) ? kColChevronDisabled
                 : (state == 2) ? kColChevronFocus
                                : kColChevronIdle;
    for (auto& bar : rec->chevronBars) {
        SetSolidRectColour(bar, col);
    }
}

void HideNativeComboArrows(void* widget) {
    void* prevBtn = nullptr;
    void* nextBtn = nullptr;
    SafeReadPtr(reinterpret_cast<uintptr_t>(widget) + kOffComboPrevArrow, &prevBtn);
    SafeReadPtr(reinterpret_cast<uintptr_t>(widget) + kOffComboNextArrow, &nextBtn);

    if (prevBtn) {
        void* prevRoot = GetControlRootElement(prevBtn);
        if (prevRoot) {
            SetElemVisible(prevRoot, false);
            SetElemEnabled(prevRoot, false);
        }
    }
    if (nextBtn) {
        void* nextRoot = GetControlRootElement(nextBtn);
        if (nextRoot) {
            SetElemVisible(nextRoot, false);
            SetElemEnabled(nextRoot, false);
        }
    }
}

// Hides only the arrow RectElement visual & collapses horizontal hit width to 0 while keeping
// the ButtonControl's root element visible, enabled, and at its original HEIGHT so:
//   1. Native keyboard/controller Left/Right navigation, repeat, and audio stay 100% functional.
//   2. Auto-sized sibling containers (e.g. smart_slider_tuning.uitemplate where changed_option
//      uses valign=bottom inside the arrow group) keep their exact 30 px height and alignment.
void HideArrowVisualOnly(void* arrowBtn) {
    if (!arrowBtn) return;
    void* arrowRoot = GetControlRootElement(arrowBtn);
    if (!arrowRoot) return;

    auto fnSetW = reinterpret_cast<FnUiSetFloat>(g_exeBase + kRvaUiSetWidth);
    fnSetW(arrowRoot, 0.0f);
    if (void* imgRect = FindFirstRectElement(arrowRoot)) {
        SetElemVisible(imgRect, false);
        SetElemSize(imgRect, 0.0f, 0.0f);
    }

    void* beginPtr = nullptr;
    void* endPtr = nullptr;
    if (SafeReadPtr(reinterpret_cast<uintptr_t>(arrowRoot) + kOffElemChildrenBegin, &beginPtr) &&
        SafeReadPtr(reinterpret_cast<uintptr_t>(arrowRoot) + kOffElemChildrenEnd, &endPtr) &&
        beginPtr && endPtr && endPtr > beginPtr) {
        auto** cur = reinterpret_cast<void**>(beginPtr);
        auto** end = reinterpret_cast<void**>(endPtr);
        if (end - cur <= 8) {
            for (; cur < end; ++cur) {
                if (*cur) {
                    fnSetW(*cur, 0.0f);
                }
            }
        }
    }
}

// On modded Options combos, BaseComboExtendedControl::Update (0x1408E4E07/0x8E4E3C) already
// plays the arrow's 'pressed' audio trigger on Frame N, and 1 frame later SimpleButtonControl::Update
// invokes 0x8C2C90/0x8C2E00 which ALSO plays 'play_value_changed' (double sound on every Left/Right tap!).
// On the initial tap (repeatTimer.elapsedHeld < initialDelay), step & refresh silently since 'pressed'
// just played; on hold-repeat ticks (elapsedHeld >= initialDelay), call original so repeat ticks play audio.
bool HandleComboArrowStep(void* capture, const int32_t* pRepeat, bool isNext) {
    if (!capture) return false;
    void* widget = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(capture), &widget) || !widget) return false;
    if (g_comboMap.find(widget) == g_comboMap.end()) return false;

    void* arrow = nullptr;
    SafeReadPtr(reinterpret_cast<uintptr_t>(widget) + (isNext ? kOffComboNextArrow : kOffComboPrevArrow), &arrow);
    if (arrow) {
        float initialDelay = 0.0f;
        float elapsedHeld = 0.0f;
        if (SafeReadFloat(reinterpret_cast<uintptr_t>(arrow) + kOffArrowRepeatTimer + 0x00, &initialDelay) &&
            SafeReadFloat(reinterpret_cast<uintptr_t>(arrow) + kOffArrowRepeatTimer + 0x10, &elapsedHeld)) {
            if (initialDelay > 0.0f && elapsedHeld >= initialDelay) {
                // Hold-repeat tick: let original play 'play_value_changed'
                return false;
            }
        }
    }

    (void)pRepeat;
    void* model = GetComboModel(widget);
    if (!model) return false;
    void* vtPtr = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(model), &vtPtr) || !vtPtr) return false;
    void* fnStep = nullptr;
    uintptr_t stepSlotOff = isNext ? 0x00 : 0x08;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(vtPtr) + stepSlotOff, &fnStep) || !fnStep) return false;

    reinterpret_cast<FnModelStep>(fnStep)(model);

    void* wVt = nullptr;
    if (SafeReadPtr(reinterpret_cast<uintptr_t>(widget), &wVt) && wVt) {
        void* fnRefresh = nullptr;
        if (SafeReadPtr(reinterpret_cast<uintptr_t>(wVt) + kVtableSlotRefreshDisplay * sizeof(void*), &fnRefresh) && fnRefresh) {
            reinterpret_cast<FnRefreshDisplay>(fnRefresh)(widget);
        }
    }
    return true;
}

void Hook_ComboPrevArrowClick(void* capture, const int32_t* pRepeat) {
    if (HandleComboArrowStep(capture, pRepeat, false)) return;
    using FnArrowClick = void(*)(void*, const int32_t*);
    reinterpret_cast<FnArrowClick>(g_exeBase + kRvaOrigComboPrevClickInvoke)(capture, pRepeat);
}

void Hook_ComboNextArrowClick(void* capture, const int32_t* pRepeat) {
    if (HandleComboArrowStep(capture, pRepeat, true)) return;
    using FnArrowClick = void(*)(void*, const int32_t*);
    reinterpret_cast<FnArrowClick>(g_exeBase + kRvaOrigComboNextClickInvoke)(capture, pRepeat);
}

void Hook_SliderTrackCbCopy(void* dstCapture, const void* srcCapture) {
    using FnCopyQword = void(*)(void*, const void*);
    reinterpret_cast<FnCopyQword>(g_exeBase + kRvaCopyQwordFn)(dstCapture, srcCapture);

    void* sliderWidget = nullptr;
    if (!srcCapture || !SafeReadPtr(reinterpret_cast<uintptr_t>(srcCapture), &sliderWidget) || !sliderWidget) {
        return;
    }

    void* prevBtn = nullptr;
    void* nextBtn = nullptr;
    SafeReadPtr(reinterpret_cast<uintptr_t>(sliderWidget) + kOffComboPrevArrow, &prevBtn);
    SafeReadPtr(reinterpret_cast<uintptr_t>(sliderWidget) + kOffComboNextArrow, &nextBtn);
    HideArrowVisualOnly(prevBtn);
    HideArrowVisualOnly(nextBtn);
    OnSliderConstructed(sliderWidget);
}

// ---- Cloned BaseComboExtendedControl vtable hooks ----

void* Hook_ComboDtor(void* widget, uint32_t flags) {
    auto it = g_comboMap.find(widget);
    if (it == g_comboMap.end()) {
        return widget;
    }

    ComboRecord* rec = it->second;
    void* origVt = rec->origVtable;

    if (g_dd.activeCombo == rec) {
        CloseDropdownInternal(false);
    }
    if (g_dd.pendingRestoreComboWidget == widget) {
        g_dd.pendingRestoreComboFocus = false;
        g_dd.pendingRestoreComboWidget = nullptr;
    }

    g_comboMap.erase(it);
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

void Hook_ComboUpdate(void* widget, float dt, void* inputCtx) {
    auto it = g_comboMap.find(widget);
    if (it == g_comboMap.end()) {
        return;
    }
    ComboRecord* rec = it->second;

    // 1. Run original BaseComboExtendedControl::Update so hover highlight & info panel stay 100% native
    if (rec->origVtable) {
        void* origUpdate = nullptr;
        if (SafeReadPtr(reinterpret_cast<uintptr_t>(rec->origVtable) + kVtableSlotUpdate * sizeof(void*), &origUpdate) && origUpdate) {
            reinterpret_cast<FnControlUpdate>(origUpdate)(widget, dt, inputCtx);
        }
    }

    OnGameplayOptionsTick(rec->screen);

    // 2. Keep Switch / Chevron visuals synced live (handles presets & Restore Defaults automatically)
    bool focused = false;
    bool hovered = false;
    if (inputCtx) {
        focused = reinterpret_cast<FnInputIsFocused>(g_exeBase + kRvaInputIsFocused)(inputCtx, widget) != 0;
    }
    void* focusPtr = nullptr;
    if (SafeReadPtr(reinterpret_cast<uintptr_t>(widget) + kOffControlFocusPtr, &focusPtr) && focusPtr) {
        hovered = reinterpret_cast<FnInputIsFocused>(g_exeBase + kRvaInputIsHovered)(focusPtr, widget) != 0;
    }

    if (rec->kind == ComboKind::Switch2) {
        SyncSwitchVisuals(rec);
    } else if (rec->kind == ComboKind::DropdownMulti) {
        SyncChevronVisuals(rec, focused || hovered);
    }

    // 3. Handle row activation (Enter/A/Click) when focused, enabled, and no dropdown is open.
    // Note: Left/Right arrow stepping is intentionally left 100% to native BaseComboExtendedControl::Update
    // (0x1408E4D70 -> prevArrow/nextArrow force-press -> 0x1408E56E3), which moves strictly 1 option per tap
    // with native repeat and tick audio. Stepping manually here would double-step (+2/-2)!
    if (!inputCtx || !focused || g_dd.isOpen || IsSliderTextInputActive() || !IsElemEnabled(rec->rowElem)) {
        return;
    }

    auto fnJustPressed = reinterpret_cast<FnInputCheckAction>(g_exeBase + kRvaInputIsActionJustPressed);
    const auto* actSelect = reinterpret_cast<const HashedString*>(g_exeBase + kRvaActionSelect);
    const auto* actClick  = reinterpret_cast<const HashedString*>(g_exeBase + kRvaActionCursorClick);

    bool activated = (fnJustPressed(inputCtx, actSelect, widget) != 0) ||
                     (fnJustPressed(inputCtx, actClick, widget) != 0);
    if (!activated) {
        return;
    }

    if (rec->kind == ComboKind::Switch2) {
        void* model = GetComboModel(widget);
        int32_t cur = GetModelCurrentIndex(model);
        if (cur < 0) return;

        StepModelToIndex(widget, (cur == 0) ? 1 : 0, rec->isComboIndexControl);
        SyncSwitchVisuals(rec);
    } else if (rec->kind == ComboKind::DropdownMulti) {
        OpenDropdownForCombo(rec, inputCtx);
    }
}

// ---- Factory Spy for non-Tab0 widgetType == 2 rows ----

void* Hook_ComboFactorySpyInvoke(void* capture, void** pPanel, const char** pElemPath, void** pRowElem) {
    auto* cap = reinterpret_cast<uint64_t*>(capture);
    void* screen = reinterpret_cast<void*>(cap[0]);
    auto* origVtable = reinterpret_cast<CmuiFuncVtable*>(cap[1]);

    void* widget = nullptr;
    if (origVtable && origVtable->invoke) {
        auto origInvoke = reinterpret_cast<FnWidgetFactoryInvoke>(origVtable->invoke);
        widget = origInvoke(capture, pPanel, pElemPath, pRowElem);
    }

    if (widget && pRowElem && *pRowElem) {
        OnOptionsComboWidgetCreated(screen, widget, *pRowElem);
    }
    return widget;
}

void* Hook_BoolToggleFactoryInvoke(void* capture, void** pPanel, const char** pElemPath, void** pRowElem) {
    auto origInvoke = reinterpret_cast<FnWidgetFactoryInvoke>(g_exeBase + kRvaOrigBoolToggleInvoke);
    void* widget = origInvoke(capture, pPanel, pElemPath, pRowElem);

    void* screen = nullptr;
    if (capture) {
        SafeReadPtr(reinterpret_cast<uintptr_t>(capture), &screen);
    }
    if (widget && screen && pRowElem && *pRowElem) {
        OnOptionsComboWidgetCreated(screen, widget, *pRowElem);
    }
    return widget;
}

void* Hook_EditDevFfbBoolInvoke(void* capture, void** pPanel, const char** pElemPath, void** pRowElem) {
    auto origInvoke = reinterpret_cast<FnWidgetFactoryInvoke>(g_exeBase + kRvaOrigEditDevFfbBoolInvoke);
    void* widget = origInvoke(capture, pPanel, pElemPath, pRowElem);

    void* screen = nullptr;
    if (capture) {
        SafeReadPtr(reinterpret_cast<uintptr_t>(capture), &screen);
    }
    if (widget && screen && pRowElem && *pRowElem) {
        OnOptionsComboWidgetCreated(screen, widget, *pRowElem);
    }
    return widget;
}

// ---- Phase 3: OptionsAudioScreen & EditDeviceScreen (Controls) SmartScreen hooks ----

void* Hook_AudioInfoPanelInvoke(void* capture, void** pPanel, const char** pElemPath, void** pRowElem) {
    if (capture) {
        auto* cfg = reinterpret_cast<SmartScreenConfig*>(
            reinterpret_cast<uintptr_t>(capture) - (offsetof(SmartScreenConfig, infoPanelFn) + 8)
        );
        void* screen = nullptr;
        if (SafeReadPtr(reinterpret_cast<uintptr_t>(capture), &screen) && screen) {
            g_audioScreen = screen;
            ResetOptionsComboUiForScreen(screen);
            WrapSmartScreenComboTabs(screen, cfg, 0);
        }
    }
    return reinterpret_cast<FnWidgetFactoryInvoke>(g_exeBase + kRvaOrigAudioInfoPanelInvoke)(
        capture, pPanel, pElemPath, pRowElem);
}

void Hook_AudioOnBack(void* capture) {
    if (HandleOptionsComboBackPressed(g_audioScreen)) return;
    reinterpret_cast<FnVoidCapture>(g_exeBase + kRvaOrigAudioOnBackInvoke)(capture);
}

void Hook_AudioOnApply(void* capture) {
    CloseOptionsComboDropdown(g_audioScreen);
    reinterpret_cast<FnVoidCapture>(g_exeBase + kRvaOrigAudioOnApplyInvoke)(capture);
}

void Hook_AudioOnRestore(void* capture) {
    CloseOptionsComboDropdown(g_audioScreen);
    reinterpret_cast<FnVoidCapture>(g_exeBase + kRvaOrigAudioOnRestoreInvoke)(capture);
}

void* Hook_EditDevInfoPanelInvoke(void* capture, void** pPanel, const char** pElemPath, void** pRowElem) {
    if (capture) {
        auto* cfg = reinterpret_cast<SmartScreenConfig*>(
            reinterpret_cast<uintptr_t>(capture) - (offsetof(SmartScreenConfig, infoPanelFn) + 8)
        );
        void* screen = nullptr;
        if (SafeReadPtr(reinterpret_cast<uintptr_t>(capture), &screen) && screen) {
            g_editDevScreen = screen;
            ResetOptionsComboUiForScreen(screen);
            WrapSmartScreenComboTabs(screen, cfg, 0);
        }
    }
    return reinterpret_cast<FnWidgetFactoryInvoke>(g_exeBase + kRvaOrigEditDevInfoPanelInvoke)(
        capture, pPanel, pElemPath, pRowElem);
}

void Hook_EditDevOnBack(void* capture) {
    if (HandleOptionsComboBackPressed(g_editDevScreen)) return;
    reinterpret_cast<FnVoidCapture>(g_exeBase + kRvaOrigEditDevOnBackInvoke)(capture);
}

void Hook_EditDevOnApply(void* capture) {
    CloseOptionsComboDropdown(g_editDevScreen);
    reinterpret_cast<FnVoidCapture>(g_exeBase + kRvaOrigEditDevOnApplyInvoke)(capture);
}

void InstallSrdataHook(uintptr_t vtableRva, uintptr_t guardRva,
                       void* invokeFn, void* copyFn, void* moveFn, void* destroyFn) {
    auto* vt = reinterpret_cast<CmuiFuncVtable*>(g_exeBase + vtableRva);
    vt->invoke  = invokeFn;
    vt->copy    = copyFn;
    vt->move    = moveFn;
    vt->destroy = destroyFn;
    auto* guard = reinterpret_cast<volatile int32_t*>(g_exeBase + guardRva);
    *guard = static_cast<int32_t>(0x80000001u);
}

} // namespace

bool InitOptionsComboUi(uintptr_t exeBase) {
    if (exeBase == 0) return false;
    g_exeBase = exeBase;

    void* origNoop = reinterpret_cast<void*>(exeBase + kRvaNoopFn);
    void* origCopyQword = reinterpret_cast<void*>(exeBase + kRvaCopyQwordFn);

    g_comboFactorySpyVtable = {
        reinterpret_cast<void*>(&Hook_ComboFactorySpyInvoke),
        reinterpret_cast<void*>(&CopyCapture2),
        reinterpret_cast<void*>(&CopyCapture2),
        reinterpret_cast<void*>(&NoopDestroy)
    };

    g_dropdownItemClickVtable = {
        reinterpret_cast<void*>(&Hook_OnDropdownItemClicked),
        origCopyQword,
        origCopyQword,
        origNoop
    };

    g_dropdownItemNavVtable = {
        reinterpret_cast<void*>(&Hook_OnDropdownItemNavigate),
        origCopyQword,
        origCopyQword,
        origNoop
    };

    g_dropdownHoverAnimVtable = {
        reinterpret_cast<void*>(exeBase + kRvaMenuHoverAnim),
        origCopyQword,
        origCopyQword,
        origNoop
    };

    // Hook shared AddSmartScreenBoolToggle factory in writable .srdata (covers all 21 native
    // bool toggles across Difficulty, OSD, Online, Video Basic, Audio, plus mod-injected Skip Intro).
    InstallSrdataHook(kRvaSrBoolToggleFactoryVTable, kRvaSrBoolToggleFactoryGuard,
                      reinterpret_cast<void*>(&Hook_BoolToggleFactoryInvoke),
                      nullptr,
                      reinterpret_cast<void*>(exeBase + kRvaOrigBoolToggleMove),
                      reinterpret_cast<void*>(exeBase + kRvaOrigBoolToggleDestroy));

    // Hook shared BaseSliderExtendedControl track callback copy() in writable .srdata to hide
    // visual < > arrows on all sliders while keeping native keyboard/controller Left/Right intact.
    InstallSrdataHook(kRvaSrSliderTrackCbVTable, kRvaSrSliderTrackCbGuard,
                      reinterpret_cast<void*>(exeBase + kRvaOrigSliderTrackCbInvoke),
                      reinterpret_cast<void*>(&Hook_SliderTrackCbCopy),
                      origCopyQword,
                      origNoop);

    // Hook shared BaseComboExtendedControl prev/next arrow onClick callbacks in writable .srdata
    // to suppress duplicate 'play_value_changed' audio on initial Left/Right taps (while keeping hold-repeat audio).
    InstallSrdataHook(kRvaSrComboPrevClickVTable, kRvaSrComboPrevClickGuard,
                      reinterpret_cast<void*>(&Hook_ComboPrevArrowClick),
                      origCopyQword, origCopyQword, origNoop);
    InstallSrdataHook(kRvaSrComboNextClickVTable, kRvaSrComboNextClickGuard,
                      reinterpret_cast<void*>(&Hook_ComboNextArrowClick),
                      origCopyQword, origCopyQword, origNoop);

    // Phase 3a: OptionsAudioScreen (InfoPanelFn, OnApply, OnBack, OnRestoreDefaults)
    InstallSrdataHook(kRvaSrAudioInfoPanelVTable, kRvaSrAudioInfoPanelGuard,
                      reinterpret_cast<void*>(&Hook_AudioInfoPanelInvoke),
                      origCopyQword, origCopyQword, origNoop);
    InstallSrdataHook(kRvaSrAudioOnBackVTable, kRvaSrAudioOnBackGuard,
                      reinterpret_cast<void*>(&Hook_AudioOnBack),
                      origCopyQword, origCopyQword, origNoop);
    InstallSrdataHook(kRvaSrAudioOnApplyVTable, kRvaSrAudioOnApplyGuard,
                      reinterpret_cast<void*>(&Hook_AudioOnApply),
                      origCopyQword, origCopyQword, origNoop);
    InstallSrdataHook(kRvaSrAudioOnRestoreVTable, kRvaSrAudioOnRestoreGuard,
                      reinterpret_cast<void*>(&Hook_AudioOnRestore),
                      origCopyQword, origCopyQword, origNoop);

    // Phase 3b: EditDeviceScreen (Options -> Controls -> Edit Device: Device Type + 3 FFB bool toggles)
    InstallSrdataHook(kRvaSrEditDevInfoPanelVTable, kRvaSrEditDevInfoPanelGuard,
                      reinterpret_cast<void*>(&Hook_EditDevInfoPanelInvoke),
                      origCopyQword, origCopyQword, origNoop);
    InstallSrdataHook(kRvaSrEditDevOnBackVTable, kRvaSrEditDevOnBackGuard,
                      reinterpret_cast<void*>(&Hook_EditDevOnBack),
                      origCopyQword, origCopyQword, origNoop);
    InstallSrdataHook(kRvaSrEditDevOnApplyVTable, kRvaSrEditDevOnApplyGuard,
                      reinterpret_cast<void*>(&Hook_EditDevOnApply),
                      origCopyQword, origCopyQword, origNoop);
    InstallSrdataHook(kRvaSrEditDevFfbBoolVTable, kRvaSrEditDevFfbBoolGuard,
                      reinterpret_cast<void*>(&Hook_EditDevFfbBoolInvoke),
                      nullptr,
                      reinterpret_cast<void*>(exeBase + kRvaOrigEditDevFfbBoolMove),
                      reinterpret_cast<void*>(exeBase + kRvaOrigEditDevFfbBoolDestroy));

    InitSliderTextInput(exeBase);
    g_initialized = true;
    LogInfo("[ComboUI] Initialized Switch + Label, Floating Dropdown, Slider Arrow-Hide & Audio/Controls hooks.");
    return true;
}

void RegisterVideoOptionsScreen(void* videoScreen) {
    g_videoScreen = videoScreen;
}

void ResetOptionsComboUiForScreen(void* screen) {
    if (!g_initialized) return;
    CancelSliderTextInput();
    if (g_dd.isOpen) {
        CloseDropdownInternal(false);
    }
    g_dd.Reset();
    g_dd.screen = screen;
}

void WrapSmartScreenComboTabs(void* screen, void* smartScreenConfig, int firstTab) {
    if (!g_initialized || !screen || !smartScreenConfig) return;
    auto* cfg = reinterpret_cast<SmartScreenConfig*>(smartScreenConfig);
    if (!cfg->tabsBegin || !cfg->tabsEnd || cfg->tabsEnd <= cfg->tabsBegin) return;

    ptrdiff_t tabCount = cfg->tabsEnd - cfg->tabsBegin;
    if (tabCount < 1 || tabCount > 12) return;

    int wrappedCount = 0;
    for (ptrdiff_t t = firstTab; t < tabCount; ++t) {
        TabEntry& tab = cfg->tabsBegin[t];
        if (!tab.begin || !tab.end || tab.end <= tab.begin) continue;
        ptrdiff_t rowCount = tab.end - tab.begin;
        if (rowCount < 1 || rowCount > 64) continue;

        for (ptrdiff_t i = 0; i < rowCount; ++i) {
            WidgetEntry& entry = tab.begin[i];
            if (entry.widgetType != kWidgetTypeCombo) continue;
            if (entry.factory.vtable == &g_comboFactorySpyVtable) continue;

            // Only wrap simple 1-qword capture factories (screen* in capture[0])
            // Note: AddSmartScreenBoolToggle uses heap-allocated capture in capture[0] with custom copy/destroy,
            // so we preserve its original copy/move/destroy when capture[1] isn't free — check orig copy!
            void* origCopyQword = reinterpret_cast<void*>(g_exeBase + kRvaCopyQwordFn);
            if (!entry.factory.vtable || entry.factory.vtable->copy != origCopyQword) {
                continue;
            }

            entry.factory.capture[1] = reinterpret_cast<uint64_t>(entry.factory.vtable);
            entry.factory.vtable = &g_comboFactorySpyVtable;
            ++wrappedCount;
        }
    }

    LogInfo("[ComboUI] Wrapped %d combo widget factories across tabs [%d..%td] on screen %p.",
            wrappedCount, firstTab, tabCount - 1, screen);
}

void OnOptionsComboWidgetCreated(void* screen, void* widget, void* rowElem) {
    if (!g_initialized || !screen || !widget || !rowElem) return;
    if (g_comboMap.find(widget) != g_comboMap.end()) return;

    // Verify this widget actually derives from BaseComboExtendedControl (slot 14 == BaseComboExtendedControl::Update)
    void* origVt = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(widget), &origVt) || !origVt) return;
    void* updateFn = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(origVt) + kVtableSlotUpdate * sizeof(void*), &updateFn)) return;
    if (reinterpret_cast<uintptr_t>(updateFn) != (g_exeBase + kRvaBaseComboUpdate)) {
        return;
    }

    void* model = GetComboModel(widget);
    if (!model) return;
    int64_t optionCount = GetModelOptionCount(model);
    if (optionCount < 2) return;

    bool isValueCtrl = IsComboValueControl(origVt);
    bool isIndexCtrl = !isValueCtrl && IsComboIndexControl(origVt);
    std::vector<std::string> labels;
    bool hasLabels = false;
    if (isValueCtrl) {
        hasLabels = ReadComboValueOptions(widget, labels);
    } else if (isIndexCtrl) {
        hasLabels = ReadVideoComboIndexOptions(screen, widget, labels);
    }

    if (!hasLabels) {
        return;
    }

    auto* rec = new ComboRecord();
    rec->widget = widget;
    rec->screen = screen;
    rec->rowElem = rowElem;
    rec->origVtable = origVt;
    rec->isComboValueControl = isValueCtrl;
    rec->isComboIndexControl = isIndexCtrl;

    if (!SafeCloneVtable(origVt, rec->clonedVtable, kComboVtableSlotCount)) {
        delete rec;
        return;
    }

    // Only true boolean pairs (Off/On, Disabled/Enabled, No/Yes) become Switches;
    // all other multi-option rows (including 2-option non-boolean combos like MPH/KPH,
    // Visual Only/Full, Interior Only/Any) remain Floating Combo Boxes.
    bool isBoolSwitch = (optionCount == 2) && DetectBooleanPair(screen, labels);
    void* valueText = FindChildElement(rowElem, "value");

    if (isBoolSwitch) {
        rec->kind = ComboKind::Switch2;
        rec->isBooleanPair = true;

        HideNativeComboArrows(widget);
        if (valueText) {
            reinterpret_cast<FnUiSetFloat>(g_exeBase + kRvaUiSetWidth)(valueText, 360.0f);
        }
        rec->switchTrack = CreateSolidRect(rowElem, "glmod_sw_track", kSwitchTrackX, kSwitchTrackY, kSwitchTrackW, kSwitchTrackH, kColSwitchTrackOff);
        rec->switchThumb = CreateSolidRect(rowElem, "glmod_sw_thumb", kSwitchThumbOffX, kSwitchThumbY, kSwitchThumbW, kSwitchThumbH, kColSwitchThumbOff);
        SyncSwitchVisuals(rec);

        LogInfo("[ComboUI] Upgraded boolean row -> Switch + Label (widget=%p)", widget);
    } else {
        rec->kind = ComboKind::DropdownMulti;

        HideNativeComboArrows(widget);
        if (valueText) {
            reinterpret_cast<FnUiSetFloat>(g_exeBase + kRvaUiSetWidth)(valueText, 385.0f);
        }
        // Crisp 2-leg rotated hollow 'v' chevron at right end of slot (flush with switch right edge)
        const float legTopY = kChevronCenterY - kChevronLegH * 0.5f;
        const float leftLegX  = kChevronCenterX - kChevronLegHalfSep - kChevronLegW * 0.5f;
        const float rightLegX = kChevronCenterX + kChevronLegHalfSep - kChevronLegW * 0.5f;
        rec->chevronBars[0] = CreateSolidRect(rowElem, "glmod_dd_ch0", leftLegX,  legTopY, kChevronLegW, kChevronLegH, kColChevronIdle,  45.0f);
        rec->chevronBars[1] = CreateSolidRect(rowElem, "glmod_dd_ch1", rightLegX, legTopY, kChevronLegW, kChevronLegH, kColChevronIdle, -45.0f);
        SyncChevronVisuals(rec, false);

        LogInfo("[ComboUI] Upgraded %lld-option row -> Floating Combo Box (widget=%p)",
                static_cast<long long>(optionCount), widget);
    }

    rec->clonedVtable[kVtableSlotDtor]   = reinterpret_cast<void*>(&Hook_ComboDtor);
    rec->clonedVtable[kVtableSlotUpdate] = reinterpret_cast<void*>(&Hook_ComboUpdate);
    SafeWritePtr(reinterpret_cast<uintptr_t>(widget), rec->clonedVtable);

    g_comboMap[widget] = rec;
}

bool HandleOptionsComboBackPressed(void* screen) {
    if (!g_initialized) return false;
    if (HandleSliderTextInputBackPressed()) {
        return true;
    }
    if (screen && g_dd.screen && screen != g_dd.screen) return false;
    if (g_dd.isOpen) {
        g_dd.backSuppressFrames = 6;
        CloseDropdownInternal(true);
        return true;
    }
    if (g_dd.backSuppressFrames > 0) {
        g_dd.backSuppressFrames = 0;
        return true;
    }
    return false;
}

void CloseOptionsComboDropdown(void* screen) {
    if (!g_initialized) return;
    CancelSliderTextInput();
    if (!g_dd.isOpen) return;
    if (screen && g_dd.screen && screen != g_dd.screen) return;
    CloseDropdownInternal(false);
}

bool IsOptionsComboDropdownOpen() {
    return g_initialized && g_dd.isOpen;
}

} // namespace glmod
