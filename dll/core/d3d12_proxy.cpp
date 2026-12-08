#include "camera/fov_controller.h"
#include "core/logger.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <cstdint>
#include <cstring>
#include <mutex>

extern "C" {

// Export pointer table referenced by d3d12_thunks.asm (slot = ordinal - 99).
void* g_realD3D12Procs[19] = {};

} // extern "C"

namespace {

HMODULE g_selfModule = nullptr;
HMODULE g_realD3D12 = nullptr;

using FnD3D12CreateDevice = HRESULT(WINAPI*)(void* pAdapter, uint32_t minimumFeatureLevel, const void* riid, void** ppDevice);

constexpr const char* kExportNames[19] = {
    nullptr,                                          // @99  NONAME
    "SetAppCompatStringPointer",                      // @100
    "D3D12CreateDevice",                              // @101
    "D3D12GetDebugInterface",                         // @102
    "D3D12CoreCreateLayeredDevice",                   // @103
    "D3D12CoreGetLayeredDeviceSize",                  // @104
    "D3D12CoreRegisterLayers",                        // @105
    "D3D12CreateRootSignatureDeserializer",           // @106
    "D3D12CreateVersionedRootSignatureDeserializer",  // @107
    "D3D12DeviceRemovedExtendedData",                 // @108
    "D3D12EnableExperimentalFeatures",                // @109
    "D3D12GetInterface",                              // @110
    "D3D12PIXEventsReplaceBlock",                     // @111
    "D3D12PIXGetThreadInfo",                          // @112
    "D3D12PIXNotifyWakeFromFenceSignal",              // @113
    "D3D12PIXReportCounter",                          // @114
    "D3D12SerializeRootSignature",                    // @115
    "D3D12SerializeVersionedRootSignature",           // @116
    "GetBehaviorValue",                               // @117
};

} // namespace

extern "C" {

void EnsureRealD3D12Loaded() {
    static std::once_flag s_loadOnce;
    std::call_once(s_loadOnce, []() {
        wchar_t sysDir[MAX_PATH]{};
        UINT n = GetSystemDirectoryW(sysDir, MAX_PATH);
        if (n > 0 && n + 12 < MAX_PATH) {
            std::memcpy(sysDir + n, L"\\d3d12.dll", 11 * sizeof(wchar_t));
            g_realD3D12 = LoadLibraryW(sysDir);
        }
        if (g_realD3D12 == nullptr) {
            g_realD3D12 = LoadLibraryW(L"C:\\Windows\\System32\\d3d12.dll");
        }
        if (g_realD3D12 != nullptr) {
            for (int i = 0; i < 19; ++i) {
                if (kExportNames[i] != nullptr) {
                    g_realD3D12Procs[i] = reinterpret_cast<void*>(GetProcAddress(g_realD3D12, kExportNames[i]));
                } else {
                    g_realD3D12Procs[i] = reinterpret_cast<void*>(GetProcAddress(g_realD3D12, MAKEINTRESOURCEA(99 + i)));
                }
            }
        }
    });
}

HRESULT WINAPI Proxy_D3D12CreateDevice(void* pAdapter, uint32_t minimumFeatureLevel, const void* riid, void** ppDevice) {
    EnsureRealD3D12Loaded();
    auto realFn = reinterpret_cast<FnD3D12CreateDevice>(g_realD3D12Procs[2]);
    if (!realFn) {
        return E_FAIL;
    }
    HRESULT hr = realFn(pAdapter, minimumFeatureLevel, riid, ppDevice);
    if (SUCCEEDED(hr) && ppDevice != nullptr && *ppDevice != nullptr) {
        // Launch background worker lazily after D3D12 initialization (post-Denuvo unpack).
        glmod::StartModWorker(g_selfModule);
    }
    return hr;
}

} // extern "C"

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpvReserved) {
    if (fdwReason == DLL_PROCESS_ATTACH) {
        g_selfModule = hinstDLL;
        DisableThreadLibraryCalls(hinstDLL);
    } else if (fdwReason == DLL_PROCESS_DETACH) {
        // Avoid joining threads or calling FreeLibrary during process termination (lpvReserved != nullptr).
        if (lpvReserved == nullptr) {
            glmod::StopModWorker();
            if (g_realD3D12 != nullptr) {
                FreeLibrary(g_realD3D12);
                g_realD3D12 = nullptr;
            }
        }
    }
    return TRUE;
}
