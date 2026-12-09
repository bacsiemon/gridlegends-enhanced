#include "menus/main_menu_options_list.h"
#include "config/settings.h"
#include "core/logger.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace glmod {
namespace {

// Verified offline RVAs in GridLegends.exe (base 0x140000000, size 438845000)
constexpr uintptr_t kRvaNoopFn                 = 0x0007D8B0;
constexpr uintptr_t kRvaCopyQwordFn            = 0x001D9970;
constexpr uintptr_t kRvaGetRootElement         = 0x00293B90;
constexpr uintptr_t kRvaSetEngineString        = 0x00371F40;
constexpr uintptr_t kRvaCreateButtonWidget     = 0x0040FA40;
constexpr uintptr_t kRvaDestroyTemplateBuilder = 0x008C1850;
constexpr uintptr_t kRvaAttachChildElement     = 0x008C9800;
constexpr uintptr_t kRvaFindChildById          = 0x008CE900;
constexpr uintptr_t kRvaFindElementByPath      = 0x008CE9F0;
constexpr uintptr_t kRvaGetLocalizedString     = 0x008D0D90;
constexpr uintptr_t kRvaBuildTemplate          = 0x008D3610;
constexpr uintptr_t kRvaUiSetHeight            = 0x008DF460;
constexpr uintptr_t kRvaUiSetEnabled           = 0x008DF5A0;
constexpr uintptr_t kRvaUiSetMargin            = 0x008DFB60;
constexpr uintptr_t kRvaUiSetVisible           = 0x008E3090;
constexpr uintptr_t kRvaUiSetWidth             = 0x008E33D0;
constexpr uintptr_t kRvaInitTemplateBuilder    = 0x008EEFA0;
constexpr uintptr_t kRvaInitTemplateRef        = 0x008EF1B0;
constexpr uintptr_t kRvaGetUiAllocator         = 0x008F8250;

// FrontendTabOptionsScreen (0x140476DA0, frontend_tab_options.uitemplate)
// Writable .srdata CmuiFunc vtable & MSVC init guard for SetupBackPrompt (0x140477000),
// which runs right after all 8 vanilla grid panels are created and immediately before
// FrontendTabOptionsScreen::Init (0x14047791E) sets initial focus from [screen + 0x590].
constexpr uintptr_t kRvaSrBackPromptVTable     = 0x01A77130;
constexpr uintptr_t kRvaSrBackPromptGuard      = 0x01A77150;
constexpr uintptr_t kRvaOrigBackPromptInvoke   = 0x00476D90; // -> 0x476F00

constexpr uintptr_t kOffInitialFocusButton     = 0x0590;     // ButtonControl* focused on open

// AudioSystem (0x141A15550 -> vtable 0x14905C8; +0x5E0 = UI Wwise SoundEmitter, vtable[3] = PostEvent)
constexpr uintptr_t kRvaAudioSystemVTable      = 0x014905C8;
constexpr uintptr_t kRvaAudioSystemPtr         = 0x01A15550;
constexpr uintptr_t kRvaDefaultAudioObjId      = 0x01B049F4;
constexpr uintptr_t kOffAudioSoundEmitter      = 0x05E0;
constexpr size_t    kVtableSlotBtnSetHoverCb   = 18;         // +0x90 ButtonControl::SetHoverCallback

constexpr int8_t kMarginTop                    = 0;
constexpr int8_t kMarginLeft                   = 2;

// Layout in 1920x1080 virtual UI space:
// Matches smart_screen.uitemplate's tab_element origin (110, 208) so smart_button's
// inner 418x44 card starts at (112, 210), flush with the screen title and vanilla grid left edge.
constexpr float kListLeftX                     = 110.0f;
constexpr float kListTopY                      = 208.0f;
constexpr float kListItemW                     = 422.0f;
constexpr float kListItemH                     = 48.0f;
constexpr float kListRowStepY                  = 50.0f;

struct OptionEntryDesc {
    const char* vanillaPanelId;
    const char* lngKey;
    const char* fallbackLabel;
    uintptr_t origClickRva;
};

constexpr int kOptionCount = 8;

// Exact 0..7 enum & visual reading order verified against 0x140477D44 & 0x141A1B120.
constexpr std::array<OptionEntryDesc, kOptionCount> kOptionItems = {{
    {"gameplay_panel",        "lng_gameplay_options_button",        "Gameplay",        0x00410EC0},
    {"controls_panel",        "lng_controls_options_button",        "Controls",        0x00416C60},
    {"video_panel",           "lng_video_options_button",           "Video",           0x00476C40},
    {"audio_panel",           "lng_audio_options_button",           "Audio",           0x00476CD0},
    {"legal_panel",           "lng_legal_options_button",           "Legal",           0x00476D10},
    {"credits_panel",         "lng_credits_options_button",         "Credits",         0x00476D50},
    {"ea_account_panel",      "lng_eula_button",                    "EA Account",      0x00476C00},
    {"save_management_panel", "lng_save_management_options_button", "Save Management", 0x00476C90},
}};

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

using FnVoidCapture         = void(*)(void* capture);
using FnGetRootElement      = void**(*)(void* obj, void** outPtr);
using FnFindChildById       = void*(*)(void* elem, const char* id);
using FnFindElementByPath   = void**(*)(void* obj, void** outPtr, const char* path);
using FnGetLocalizedString  = const char*(*)(void* screen, const char* lngKey);
using FnUiSetBool           = void(*)(void* elem, uint8_t val);
using FnUiSetFloat          = void(*)(void* elem, float val);
using FnUiSetMargin         = void(*)(void* elem, int8_t side, float val);
using FnInitTemplateRef     = void*(*)(uint64_t* outHash, const char* templateId);
using FnInitTemplateBuilder = void*(*)(void* builder, const uint64_t* tplHash);
using FnSetEngineString     = void(*)(void* engStr, const char* cstr);
using FnBuildTemplate       = void**(*)(void* builder, void** outUniquePtr);
using FnDestroyTemplateBldr = void(*)(void* builder);
using FnAttachChildElement  = void*(*)(void* parentElem, void** pUniqueElem);
using FnCreateButtonWidget  = void*(*)(void* screen, void* panel, const char* elemPath, const char* label, CmuiFunc* onClick, uint8_t flag);
using FnSetHoverCallback    = void(*)(void* control, CmuiFunc* cb);
using FnGetUiAllocator      = void*(*)();
using FnTextElemSetText     = void(*)(void* textElem, const char* text);
using FnPostAudioEventByName = uint32_t(*)(void* emitter, const char* eventName, uint64_t a3, uint64_t a4,
                                           uint64_t a5, uint8_t a6, uint64_t a7, uint32_t gameObjId);

uintptr_t g_exeBase = 0;
int g_lastClickedOption = -1;
void* g_suppressInitialHoverBtn = nullptr;
CmuiFuncVtable g_optionItemClickVtable{};
CmuiFuncVtable g_optionItemHoverVtable{};

bool SafeReadPtr(uintptr_t addr, void** outPtr) {
    if (addr < 0x10000) return false;
    __try {
        *outPtr = *reinterpret_cast<void* const*>(addr);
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

bool SafeReadUInt32(uintptr_t addr, uint32_t* outVal) {
    if (addr < 0x10000) return false;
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

void CopyCapture2(void* dst, const void* src) {
    std::memcpy(dst, src, 16);
}

void NoopDestroy(void*) {}

void* GetControlRootElement(void* control) {
    if (!control || g_exeBase == 0) return nullptr;
    auto fnGetRoot = reinterpret_cast<FnGetRootElement>(g_exeBase + kRvaGetRootElement);
    uint64_t buf[8] = {};
    void** slot = fnGetRoot(control, reinterpret_cast<void**>(buf));
    return slot ? *slot : nullptr;
}

void* FindChildElement(void* parentElem, const char* id) {
    if (!parentElem || !id || !id[0] || g_exeBase == 0) return nullptr;
    return reinterpret_cast<FnFindChildById>(g_exeBase + kRvaFindChildById)(parentElem, id);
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
    // Use halign=left (0), valign=top (0) so RefElement matches exact (w, h) hitbox.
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

void PostUiAudioEvent(const char* eventName) {
    if (!eventName || !eventName[0] || g_exeBase == 0) return;
    void* audioSys = nullptr;
    if (!SafeReadPtr(g_exeBase + kRvaAudioSystemPtr, &audioSys) || !audioSys) return;
    void* audioVt = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(audioSys), &audioVt) ||
        reinterpret_cast<uintptr_t>(audioVt) != (g_exeBase + kRvaAudioSystemVTable)) {
        return;
    }
    void* emitter = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(audioSys) + kOffAudioSoundEmitter, &emitter) || !emitter) return;
    void* emitterVt = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(emitter), &emitterVt) || !emitterVt) return;
    void* fnPost = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(emitterVt) + 0x18, &fnPost) || !fnPost) return;
    uint32_t defaultObjId = 0;
    if (!SafeReadUInt32(g_exeBase + kRvaDefaultAudioObjId, &defaultObjId)) return;

    reinterpret_cast<FnPostAudioEventByName>(fnPost)(emitter, eventName, 0, 0, 0, 0, 0, defaultObjId);
}

void Hook_OptionItemHover(void* capture, const int32_t* pHoverState) {
    if (!capture || !pHoverState || *pHoverState != 0) return;
    void* btn = reinterpret_cast<void*>(reinterpret_cast<const uint64_t*>(capture)[0]);
    if (btn && btn == g_suppressInitialHoverBtn) {
        g_suppressInitialHoverBtn = nullptr;
        return;
    }
    g_suppressInitialHoverBtn = nullptr;
    PostUiAudioEvent("Play_ui_navigation_mainMenu_cursor");
}

void Hook_OptionItemClick(void* capture) {
    if (!capture || g_exeBase == 0) return;
    const auto* cap = reinterpret_cast<const uint64_t*>(capture);
    void* screen = reinterpret_cast<void*>(cap[0]);
    int idx = static_cast<int>(cap[1]);
    if (!screen || idx < 0 || idx >= kOptionCount) return;

    g_lastClickedOption = idx;
    uint64_t origCap[8] = {};
    origCap[0] = reinterpret_cast<uint64_t>(screen);
    reinterpret_cast<FnVoidCapture>(g_exeBase + kOptionItems[idx].origClickRva)(origCap);
}

void TransformOptionsGridToList(void* screen) {
    if (!screen || g_exeBase == 0 || !GetSettings().enabled) return;

    void* rootElem = GetControlRootElement(screen);
    if (!rootElem) {
        LogWarn("[OptionsList] Failed to get FrontendTabOptionsScreen root element.");
        return;
    }

    // Idempotent guard: SetupBackPrompt's CmuiFunc move can run more than once per Init.
    if (FindChildElement(rootElem, "glmod_opt_item_0") != nullptr) {
        return;
    }

    auto fnCreateBtn = reinterpret_cast<FnCreateButtonWidget>(g_exeBase + kRvaCreateButtonWidget);
    auto fnGetLng    = reinterpret_cast<FnGetLocalizedString>(g_exeBase + kRvaGetLocalizedString);

    // 1. Build all 8 native smart_button list items first; only hide the vanilla grid if all succeed.
    void* createdElems[kOptionCount] = {};
    void* createdBtns[kOptionCount] = {};
    bool allOk = true;

    for (int i = 0; i < kOptionCount; ++i) {
        char elemId[32] = {};
        std::snprintf(elemId, sizeof(elemId), "glmod_opt_item_%d", i);

        void* elem = InstantiateTemplateInto(rootElem, "smart_button", elemId);
        if (!elem) {
            LogWarn("[OptionsList] Failed to instantiate smart_button for slot %d (%s).", i, kOptionItems[i].fallbackLabel);
            allOk = false;
            break;
        }

        SetElemSize(elem, kListItemW, kListItemH);
        SetElemPos(elem, kListLeftX, kListTopY + static_cast<float>(i) * kListRowStepY);

        const char* label = fnGetLng(screen, kOptionItems[i].lngKey);
        if (!label || !label[0]) {
            label = kOptionItems[i].fallbackLabel;
        }

        CmuiFunc onClick{};
        onClick.vtable = &g_optionItemClickVtable;
        onClick.capture[0] = reinterpret_cast<uint64_t>(screen);
        onClick.capture[1] = static_cast<uint64_t>(i);

        void* btn = fnCreateBtn(screen, screen, elemId, label, &onClick, 0);
        if (!btn) {
            LogWarn("[OptionsList] CreateButtonWidget failed for slot %d (%s).", i, kOptionItems[i].fallbackLabel);
            allOk = false;
            break;
        }

        if (void* labelElem = FindChildElement(elem, "label")) {
            SetTextElementText(labelElem, label);
        }

        // Register hover callback on ButtonControl::vtable[18] (+0x90) to play the native
        // main menu cursor sound (frontend_tab_options.uitemplate has no 'play_hover_on' anim).
        void* btnVt = nullptr;
        if (SafeReadPtr(reinterpret_cast<uintptr_t>(btn), &btnVt) && btnVt) {
            void* fnSetHover = nullptr;
            if (SafeReadPtr(reinterpret_cast<uintptr_t>(btnVt) + kVtableSlotBtnSetHoverCb * sizeof(void*), &fnSetHover) && fnSetHover) {
                CmuiFunc hoverCb{};
                hoverCb.vtable = &g_optionItemHoverVtable;
                hoverCb.capture[0] = reinterpret_cast<uint64_t>(btn);
                reinterpret_cast<FnSetHoverCallback>(fnSetHover)(btn, &hoverCb);
            }
        }

        createdElems[i] = elem;
        createdBtns[i] = btn;
    }

    if (!allOk) {
        for (int i = 0; i < kOptionCount; ++i) {
            if (createdElems[i]) {
                SetElemVisible(createdElems[i], false);
                SetElemEnabled(createdElems[i], false);
            }
        }
        return;
    }

    // 2. Hide and disable all 8 vanilla 4x2 grid tile panels so neither rendering nor FocusManager sees them.
    int hiddenCount = 0;
    for (int i = 0; i < kOptionCount; ++i) {
        void* panelElem = FindChildElement(rootElem, kOptionItems[i].vanillaPanelId);
        if (!panelElem) {
            panelElem = FindElementByPath(screen, kOptionItems[i].vanillaPanelId);
        }
        if (panelElem) {
            SetElemVisible(panelElem, false);
            SetElemEnabled(panelElem, false);
            ++hiddenCount;
        }
    }

    // 3. Point [screen + 0x590] at our initial list button so FrontendTabOptionsScreen::Init (0x14047791E)
    //    hands native initial focus to it (restoring the last-opened sub-screen item once on return).
    int focusIdx = (g_lastClickedOption >= 0 && g_lastClickedOption < kOptionCount) ? g_lastClickedOption : 0;
    g_lastClickedOption = -1;
    g_suppressInitialHoverBtn = createdBtns[focusIdx];
    SafeWritePtr(reinterpret_cast<uintptr_t>(screen) + kOffInitialFocusButton, createdBtns[focusIdx]);

    LogInfo("[OptionsList] Replaced main menu Options grid (%d tiles hidden) with %d-item list (initial focus=%d).",
            hiddenCount, kOptionCount, focusIdx);
}

void Hook_BackPromptInvoke(void* capture) {
    g_lastClickedOption = -1;
    if (g_exeBase != 0) {
        reinterpret_cast<FnVoidCapture>(g_exeBase + kRvaOrigBackPromptInvoke)(capture);
    }
}

void Hook_BackPromptMove(void* dst, const void* src) {
    if (dst && src) {
        std::memcpy(dst, src, 8);
        void* screen = nullptr;
        if (SafeReadPtr(reinterpret_cast<uintptr_t>(src), &screen) && screen) {
            TransformOptionsGridToList(screen);
        }
    }
}

} // namespace

bool InstallMainMenuOptionsListHooks(uintptr_t exeBase) {
    if (exeBase == 0) return false;
    g_exeBase = exeBase;

    g_optionItemClickVtable.invoke  = reinterpret_cast<void*>(&Hook_OptionItemClick);
    g_optionItemClickVtable.copy    = reinterpret_cast<void*>(&CopyCapture2);
    g_optionItemClickVtable.move    = reinterpret_cast<void*>(&CopyCapture2);
    g_optionItemClickVtable.destroy = reinterpret_cast<void*>(&NoopDestroy);

    g_optionItemHoverVtable.invoke  = reinterpret_cast<void*>(&Hook_OptionItemHover);
    g_optionItemHoverVtable.copy    = reinterpret_cast<void*>(exeBase + kRvaCopyQwordFn);
    g_optionItemHoverVtable.move    = reinterpret_cast<void*>(exeBase + kRvaCopyQwordFn);
    g_optionItemHoverVtable.destroy = reinterpret_cast<void*>(exeBase + kRvaNoopFn);

    auto* backVt = reinterpret_cast<CmuiFuncVtable*>(exeBase + kRvaSrBackPromptVTable);
    bool ok = true;
    ok &= SafeWritePtr(reinterpret_cast<uintptr_t>(&backVt->invoke),  reinterpret_cast<void*>(&Hook_BackPromptInvoke));
    ok &= SafeWritePtr(reinterpret_cast<uintptr_t>(&backVt->copy),    reinterpret_cast<void*>(exeBase + kRvaCopyQwordFn));
    ok &= SafeWritePtr(reinterpret_cast<uintptr_t>(&backVt->move),    reinterpret_cast<void*>(&Hook_BackPromptMove));
    ok &= SafeWritePtr(reinterpret_cast<uintptr_t>(&backVt->destroy), reinterpret_cast<void*>(exeBase + kRvaNoopFn));
    ok &= SafeWriteUInt32(exeBase + kRvaSrBackPromptGuard, 0x80000001u);

    if (ok) {
        LogInfo("[OptionsList] Installed FrontendTabOptionsScreen .srdata hook (vtable=0x%llX).",
                static_cast<unsigned long long>(exeBase + kRvaSrBackPromptVTable));
    } else {
        LogWarn("[OptionsList] Failed to install FrontendTabOptionsScreen .srdata hook.");
    }
    return ok;
}

} // namespace glmod
