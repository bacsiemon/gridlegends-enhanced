#include "hud/minimap_circle.h"
#include "core/d3d12_proxy.h"
#include "core/logger.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3d12.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>

namespace glmod {
namespace {

// Verified RVAs in GridLegends.exe (base 0x140000000)
constexpr uintptr_t kRvaFindChildById      = 0x008CE900; // UIElement::FindChildById(parent, id)
constexpr uintptr_t kRvaRectGetTexture     = 0x008F62C0; // RectElement::GetTexture(rect, paramName)

// Verified NeCMUITexture / NeGfx2ShaderResourceView / D3D12Texture offsets:
//   0xD59B75 / 0xD59C66: [NeCMUITexture + 0x20] = D3D12Texture* (ImageResource), [NeCMUITexture + 0x28] = SRV/view
//   Live-verified UI .tga SRV: [view + 0x60] = D3D12Texture* (whereas +0x30 holds 0xFFFFFFFFFFFFFFFF)
//   0xD5E6E5 legacy view:     [view + 0x30] = D3D12Texture*
//   0xD4FE58 / 0xD5E6EC: [D3D12Texture + 0x28] = uint32_t width, [+0x2C] = uint32_t height
//   0x95845D / 0x958A34 / 0x958B36: [D3D12Texture + 0xD8] = ID3D12Resource*
constexpr uintptr_t kOffCmuiTexDirectImg   = 0x20;
constexpr uintptr_t kOffCmuiTexView        = 0x28;
constexpr uintptr_t kOffSrvViewToTex       = 0x60;
constexpr uintptr_t kOffLegacyViewToTex    = 0x30;
constexpr uintptr_t kOffD3d12TexWidth      = 0x28;
constexpr uintptr_t kOffD3d12TexHeight     = 0x2C;
constexpr uintptr_t kOffD3d12TexResource   = 0xD8;

constexpr uint32_t kMinimapTexSize         = 128;
constexpr uint32_t kMinimapTexBlocks       = kMinimapTexSize / 4; // 32
constexpr uint32_t kMinimapTexRowPitch     = kMinimapTexBlocks * 16; // 512 (256-byte aligned)
constexpr uint32_t kMinimapTexBytes        = kMinimapTexBlocks * kMinimapTexRowPitch; // 16384

using FnFindChildById  = void*(*)(void* parentElem, const char* id);
using FnRectGetTexture = void*(*)(void* rectElem, const char* paramName);

enum MinimapTexStyle : uint8_t {
    TEX_STYLE_DEFAULT         = 0,
    TEX_STYLE_CIRCLE_EXPANDED = 1,
    TEX_STYLE_SQUARE          = 2,
};

MinimapTexStyle ToTexStyle(HudMinimapType type) {
    switch (type) {
        case HUD_MINIMAP_TYPE_CIRCLE_EXPANDED: return TEX_STYLE_CIRCLE_EXPANDED;
        case HUD_MINIMAP_TYPE_SQUARE:
        case HUD_MINIMAP_TYPE_FULL_VIEW:       return TEX_STYLE_SQUARE;
        default:                               return TEX_STYLE_DEFAULT;
    }
}

const char* TexStyleName(MinimapTexStyle s) {
    switch (s) {
        case TEX_STYLE_CIRCLE_EXPANDED: return "CircleExpanded";
        case TEX_STYLE_SQUARE:          return "Square";
        default:                        return "Default";
    }
}

std::mutex g_patchMutex;
ID3D12Resource* g_patchedMaskRes   = nullptr;
ID3D12Resource* g_patchedBgRes     = nullptr;
MinimapTexStyle g_appliedMaskStyle = TEX_STYLE_DEFAULT;
MinimapTexStyle g_appliedBgStyle   = TEX_STYLE_DEFAULT;

ID3D12Resource* g_vanillaMaskRes = nullptr;
ID3D12Resource* g_vanillaBgRes   = nullptr;
uint8_t g_vanillaMaskBc7[kMinimapTexBytes]{};
uint8_t g_vanillaBgBc7[kMinimapTexBytes]{};
bool g_hasVanillaMask = false;
bool g_hasVanillaBg   = false;

// Official BC7 4-bit interpolation weights (0..64)
constexpr int kBc7Weights4[16] = {
    0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64
};

void WriteBits(uint8_t blk[16], int bitPos, int bitCount, uint32_t value) {
    for (int i = 0; i < bitCount; ++i) {
        if ((value >> i) & 1u) {
            int pos = bitPos + i;
            blk[pos >> 3] |= static_cast<uint8_t>(1u << (pos & 7));
        }
    }
}

uint8_t EvalCircleFalloff(int px, int py, float solidR, float outerR) {
    const float dx = static_cast<float>(px) - 63.5f;
    const float dy = static_cast<float>(py) - 63.5f;
    const float r = std::hypot(dx, dy) / 63.5f;
    if (r <= solidR) return 255u;
    if (r >= outerR) return 0u;
    const float u = (outerR - r) / (outerR - solidR);
    const float s = u * u * (3.0f - 2.0f * u); // smoothstep
    int v = static_cast<int>(std::lround(s * 255.0f));
    return static_cast<uint8_t>(std::clamp(v, 0, 255));
}

uint8_t EvalSquareMask(int px, int py, float /*p0*/, float /*p1*/) {
    return (px >= 1 && px <= 126 && py >= 1 && py <= 126) ? 255u : 0u;
}

using FnEvalMaskPixel = uint8_t(*)(int px, int py, float p0, float p1);

// Encodes a 128x128 single-channel mask texture as BC7 Mode 6 (1 subset, 7-bit RGBA + 1 P-bit, 4-bit indices).
// - encodeInRed == true  (minimap_mask.tga): R = mask, G = B = A = 255 (minimap shader reads .r)
// - encodeInRed == false (minimap.tga):      R = G = B = 255, A = mask (alpha_blending reads .a)
void EncodeBc7Mode6Mask128(uint8_t outBlocks[kMinimapTexBytes],
                           bool encodeInRed,
                           FnEvalMaskPixel evalFn,
                           float param0,
                           float param1) {
    std::memset(outBlocks, 0, kMinimapTexBytes);

    for (uint32_t by = 0; by < kMinimapTexBlocks; ++by) {
        for (uint32_t bx = 0; bx < kMinimapTexBlocks; ++bx) {
            uint8_t vals[16]{};
            uint8_t vMin = 255u;
            uint8_t vMax = 0u;
            for (uint32_t py = 0; py < 4; ++py) {
                for (uint32_t px = 0; px < 4; ++px) {
                    uint8_t v = evalFn(static_cast<int>(bx * 4 + px),
                                       static_cast<int>(by * 4 + py),
                                       param0, param1);
                    vals[py * 4 + px] = v;
                    if (v < vMin) vMin = v;
                    if (v > vMax) vMax = v;
                }
            }

            // Endpoints e0 and e1 (ordered so pixel 0 index has MSB == 0, i.e., index < 8)
            uint8_t e0 = vMin;
            uint8_t e1 = vMax;
            if (e0 != e1) {
                int d0 = std::abs(static_cast<int>(vals[0]) - static_cast<int>(e0));
                int d1 = std::abs(static_cast<int>(vals[0]) - static_cast<int>(e1));
                if (d1 < d0) {
                    std::swap(e0, e1);
                }
            }

            uint32_t c0 = static_cast<uint32_t>(e0 >> 1);
            uint32_t c1 = static_cast<uint32_t>(e1 >> 1);
            uint32_t p0 = static_cast<uint32_t>(e0 & 1u);
            uint32_t p1 = static_cast<uint32_t>(e1 & 1u);

            uint32_t r0 = encodeInRed ? c0 : 127u;
            uint32_t r1 = encodeInRed ? c1 : 127u;
            uint32_t g0 = 127u, g1 = 127u;
            uint32_t b0 = 127u, b1 = 127u;
            uint32_t a0 = encodeInRed ? 127u : c0;
            uint32_t a1 = encodeInRed ? 127u : c1;

            uint8_t* blk = outBlocks + (by * kMinimapTexBlocks + bx) * 16;
            // Mode 6 header: 0b1000000 (7 bits)
            WriteBits(blk, 0,  7, 0x40u);
            WriteBits(blk, 7,  7, r0);
            WriteBits(blk, 14, 7, r1);
            WriteBits(blk, 21, 7, g0);
            WriteBits(blk, 28, 7, g1);
            WriteBits(blk, 35, 7, b0);
            WriteBits(blk, 42, 7, b1);
            WriteBits(blk, 49, 7, a0);
            WriteBits(blk, 56, 7, a1);
            WriteBits(blk, 63, 1, p0);
            WriteBits(blk, 64, 1, p1);

            const int full0 = static_cast<int>(e0);
            const int full1 = static_cast<int>(e1);
            for (int i = 0; i < 16; ++i) {
                uint32_t bestIdx = 0;
                if (full0 != full1) {
                    const int maxIdx = (i == 0) ? 7 : 15;
                    int bestErr = 100000;
                    for (int idx = 0; idx <= maxIdx; ++idx) {
                        int w = kBc7Weights4[idx];
                        int interp = ((64 - w) * full0 + w * full1 + 32) >> 6;
                        int err = std::abs(static_cast<int>(vals[i]) - interp);
                        if (err < bestErr) {
                            bestErr = err;
                            bestIdx = static_cast<uint32_t>(idx);
                        }
                    }
                }
                if (i == 0) {
                    WriteBits(blk, 65, 3, bestIdx & 7u);
                } else {
                    WriteBits(blk, 68 + (i - 1) * 4, 4, bestIdx & 15u);
                }
            }
        }
    }
}

void EncodeBc7Mode6Circle128(uint8_t outBlocks[kMinimapTexBytes],
                             bool encodeInRed,
                             float solidR,
                             float outerR) {
    EncodeBc7Mode6Mask128(outBlocks, encodeInRed, &EvalCircleFalloff, solidR, outerR);
}

void EncodeBc7Mode6Square128(uint8_t outBlocks[kMinimapTexBytes], bool encodeInRed) {
    EncodeBc7Mode6Mask128(outBlocks, encodeInRed, &EvalSquareMask, 0.0f, 0.0f);
}

void* SafeFindChild(uintptr_t exeBase, void* parent, const char* id) {
    if (!exeBase || !parent || !id) return nullptr;
    __try {
        return reinterpret_cast<FnFindChildById>(exeBase + kRvaFindChildById)(parent, id);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

// True if [p, p+len) lies in committed, readable, non-guard memory (avoids tripping PAGE_GUARD stacks)
bool IsReadablePtr(const void* p, size_t len) {
    const uintptr_t a = reinterpret_cast<uintptr_t>(p);
    if (a < 0x10000 || a > 0x7FFFFFFEFFFFull || (a & 7u) != 0) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(p, &mbi, sizeof(mbi)) != sizeof(mbi)) return false;
    if (mbi.State != MEM_COMMIT) return false;
    if (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) return false;
    constexpr DWORD kReadable = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY |
                                PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    if ((mbi.Protect & kReadable) == 0) return false;
    const uintptr_t regionEnd = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
    return a + len <= regionEnd;
}

bool SafeReadTexDims(void* d3d12Tex, uint32_t* w, uint32_t* h) {
    if (!d3d12Tex) return false;
    __try {
        const uintptr_t tb = reinterpret_cast<uintptr_t>(d3d12Tex);
        *w = *reinterpret_cast<const uint32_t*>(tb + kOffD3d12TexWidth);
        *h = *reinterpret_cast<const uint32_t*>(tb + kOffD3d12TexHeight);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void* ExtractCandidateD3d12Tex(void* cmuiTex, uint32_t minW, uint32_t maxW, uint32_t* outW, uint32_t* outH) {
    if (!IsReadablePtr(cmuiTex, kOffCmuiTexView + 8)) return nullptr;
    const uintptr_t cb = reinterpret_cast<uintptr_t>(cmuiTex);
    void* direct = *reinterpret_cast<void* const*>(cb + kOffCmuiTexDirectImg);
    void* view   = *reinterpret_cast<void* const*>(cb + kOffCmuiTexView);
    void* viewTex60 = nullptr;
    void* viewTex30 = nullptr;
    if (IsReadablePtr(view, kOffSrvViewToTex + 8)) {
        const uintptr_t vb = reinterpret_cast<uintptr_t>(view);
        viewTex60 = *reinterpret_cast<void* const*>(vb + kOffSrvViewToTex);
        viewTex30 = *reinterpret_cast<void* const*>(vb + kOffLegacyViewToTex);
    }
    // Try verified UI SRV (+0x60) first, then legacy view (+0x30) and direct image (+0x20)
    void* candidates[3] = { viewTex60, viewTex30, direct };
    for (void* c : candidates) {
        if (!IsReadablePtr(c, kOffD3d12TexResource + 8)) continue;
        uint32_t w = 0, h = 0;
        if (!SafeReadTexDims(c, &w, &h)) continue;
        if (w >= minW && w <= maxW && h >= minW && h <= maxW) {
            if (outW) *outW = w;
            if (outH) *outH = h;
            return c;
        }
    }
    return nullptr;
}

ID3D12Resource* SafeResolveRectDiffuse128Resource(uintptr_t exeBase, void* rectElem, DXGI_FORMAT* outFormat) {
    if (!exeBase || !rectElem) return nullptr;
    __try {
        auto fnGetTex = reinterpret_cast<FnRectGetTexture>(exeBase + kRvaRectGetTexture);
        void* cmuiTex = fnGetTex(rectElem, "diffuseTexture");
        if (!cmuiTex) return nullptr;

        void* d3d12Tex = ExtractCandidateD3d12Tex(cmuiTex, kMinimapTexSize, kMinimapTexSize, nullptr, nullptr);
        if (!d3d12Tex) return nullptr;

        const uintptr_t tb = reinterpret_cast<uintptr_t>(d3d12Tex);
        ID3D12Resource* res = *reinterpret_cast<ID3D12Resource* const*>(tb + kOffD3d12TexResource);
        if (!IsReadablePtr(res, 8)) return nullptr;

        D3D12_RESOURCE_DESC desc = res->GetDesc();
        if (desc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D ||
            desc.Width != kMinimapTexSize ||
            desc.Height != kMinimapTexSize ||
            desc.DepthOrArraySize != 1 ||
            desc.MipLevels != 1) {
            return nullptr;
        }
        if (desc.Format != DXGI_FORMAT_BC7_UNORM &&
            desc.Format != DXGI_FORMAT_BC7_UNORM_SRGB) {
            return nullptr;
        }
        if (outFormat) *outFormat = desc.Format;
        return res;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

struct UploadItem {
    ID3D12Resource* dstRes      = nullptr;
    DXGI_FORMAT     fmt         = DXGI_FORMAT_BC7_UNORM;
    const uint8_t*  bc7Data     = nullptr;
    uint8_t*        readbackOut = nullptr; // optional: captures existing texture bytes before overwrite
};

bool UploadBc7128Batch(ID3D12Device* dev, const UploadItem* items, size_t count) {
    constexpr size_t kMaxBatch = 2;
    if (!dev || !items || count == 0 || count > kMaxBatch) return false;
    bool anyReadback = false;
    for (size_t i = 0; i < count; ++i) {
        if (!items[i].dstRes || !items[i].bc7Data) return false;
        if (items[i].readbackOut) anyReadback = true;
    }

    ID3D12CommandQueue* queue = nullptr;
    ID3D12CommandAllocator* alloc = nullptr;
    ID3D12GraphicsCommandList* cmdList = nullptr;
    ID3D12Resource* uploadBuf = nullptr;
    ID3D12Resource* readbackBuf = nullptr;
    ID3D12Fence* fence = nullptr;
    HANDLE evt = nullptr;
    bool ok = false;

    do {
        D3D12_COMMAND_QUEUE_DESC qd{};
        qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        qd.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
        qd.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
        qd.NodeMask = 0;
        if (FAILED(dev->CreateCommandQueue(&qd, __uuidof(ID3D12CommandQueue), reinterpret_cast<void**>(&queue)))) {
            break;
        }
        if (FAILED(dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                                               __uuidof(ID3D12CommandAllocator),
                                               reinterpret_cast<void**>(&alloc)))) {
            break;
        }
        if (FAILED(dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc, nullptr,
                                          __uuidof(ID3D12GraphicsCommandList),
                                          reinterpret_cast<void**>(&cmdList)))) {
            break;
        }

        D3D12_HEAP_PROPERTIES heapProps{};
        heapProps.Type = D3D12_HEAP_TYPE_UPLOAD;
        heapProps.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN;
        heapProps.MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN;
        heapProps.CreationNodeMask = 1;
        heapProps.VisibleNodeMask = 1;

        static_assert((kMinimapTexBytes % D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT) == 0,
                      "Upload slice size must satisfy D3D12 placement alignment");
        D3D12_RESOURCE_DESC bufDesc{};
        bufDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        bufDesc.Alignment = 0;
        bufDesc.Width = static_cast<uint64_t>(count) * kMinimapTexBytes;
        bufDesc.Height = 1;
        bufDesc.DepthOrArraySize = 1;
        bufDesc.MipLevels = 1;
        bufDesc.Format = DXGI_FORMAT_UNKNOWN;
        bufDesc.SampleDesc.Count = 1;
        bufDesc.SampleDesc.Quality = 0;
        bufDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        bufDesc.Flags = D3D12_RESOURCE_FLAG_NONE;

        if (FAILED(dev->CreateCommittedResource(&heapProps, D3D12_HEAP_FLAG_NONE, &bufDesc,
                                                D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                __uuidof(ID3D12Resource),
                                                reinterpret_cast<void**>(&uploadBuf)))) {
            break;
        }

        if (anyReadback) {
            D3D12_HEAP_PROPERTIES rbProps = heapProps;
            rbProps.Type = D3D12_HEAP_TYPE_READBACK;
            if (FAILED(dev->CreateCommittedResource(&rbProps, D3D12_HEAP_FLAG_NONE, &bufDesc,
                                                    D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                    __uuidof(ID3D12Resource),
                                                    reinterpret_cast<void**>(&readbackBuf)))) {
                break;
            }
        }

        void* mapped = nullptr;
        D3D12_RANGE readRange{0, 0};
        if (FAILED(uploadBuf->Map(0, &readRange, &mapped)) || !mapped) {
            break;
        }
        auto* dstBytes = static_cast<uint8_t*>(mapped);
        for (size_t i = 0; i < count; ++i) {
            std::memcpy(dstBytes + i * kMinimapTexBytes, items[i].bc7Data, kMinimapTexBytes);
        }
        uploadBuf->Unmap(0, nullptr);

        D3D12_RESOURCE_BARRIER barriers[kMaxBatch]{};
        if (anyReadback) {
            UINT rbCount = 0;
            for (size_t i = 0; i < count; ++i) {
                if (!items[i].readbackOut) continue;
                barriers[rbCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                barriers[rbCount].Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
                barriers[rbCount].Transition.pResource = items[i].dstRes;
                barriers[rbCount].Transition.Subresource = 0;
                barriers[rbCount].Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
                barriers[rbCount].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
                ++rbCount;
            }
            if (rbCount > 0) {
                cmdList->ResourceBarrier(rbCount, barriers);
            }
            for (size_t i = 0; i < count; ++i) {
                if (!items[i].readbackOut) continue;
                D3D12_TEXTURE_COPY_LOCATION srcLoc{};
                srcLoc.pResource = items[i].dstRes;
                srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                srcLoc.SubresourceIndex = 0;

                D3D12_TEXTURE_COPY_LOCATION rbLoc{};
                rbLoc.pResource = readbackBuf;
                rbLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
                rbLoc.PlacedFootprint.Offset = static_cast<uint64_t>(i) * kMinimapTexBytes;
                rbLoc.PlacedFootprint.Footprint.Format = items[i].fmt;
                rbLoc.PlacedFootprint.Footprint.Width = kMinimapTexSize;
                rbLoc.PlacedFootprint.Footprint.Height = kMinimapTexSize;
                rbLoc.PlacedFootprint.Footprint.Depth = 1;
                rbLoc.PlacedFootprint.Footprint.RowPitch = kMinimapTexRowPitch;

                cmdList->CopyTextureRegion(&rbLoc, 0, 0, 0, &srcLoc, nullptr);
            }
        }

        for (size_t i = 0; i < count; ++i) {
            barriers[i].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barriers[i].Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
            barriers[i].Transition.pResource = items[i].dstRes;
            barriers[i].Transition.Subresource = 0;
            barriers[i].Transition.StateBefore = items[i].readbackOut
                ? D3D12_RESOURCE_STATE_COPY_SOURCE
                : D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            barriers[i].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
        }
        cmdList->ResourceBarrier(static_cast<UINT>(count), barriers);

        for (size_t i = 0; i < count; ++i) {
            D3D12_TEXTURE_COPY_LOCATION dstLoc{};
            dstLoc.pResource = items[i].dstRes;
            dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            dstLoc.SubresourceIndex = 0;

            D3D12_TEXTURE_COPY_LOCATION srcLoc{};
            srcLoc.pResource = uploadBuf;
            srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            srcLoc.PlacedFootprint.Offset = static_cast<uint64_t>(i) * kMinimapTexBytes;
            srcLoc.PlacedFootprint.Footprint.Format = items[i].fmt;
            srcLoc.PlacedFootprint.Footprint.Width = kMinimapTexSize;
            srcLoc.PlacedFootprint.Footprint.Height = kMinimapTexSize;
            srcLoc.PlacedFootprint.Footprint.Depth = 1;
            srcLoc.PlacedFootprint.Footprint.RowPitch = kMinimapTexRowPitch;

            cmdList->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);
        }

        for (size_t i = 0; i < count; ++i) {
            barriers[i].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
            barriers[i].Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        }
        cmdList->ResourceBarrier(static_cast<UINT>(count), barriers);

        if (FAILED(cmdList->Close())) {
            break;
        }

        if (FAILED(dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, __uuidof(ID3D12Fence), reinterpret_cast<void**>(&fence)))) {
            break;
        }
        evt = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!evt) {
            break;
        }

        ID3D12CommandList* lists[1] = { cmdList };
        queue->ExecuteCommandLists(1, lists);
        if (FAILED(queue->Signal(fence, 1))) {
            break;
        }
        if (fence->GetCompletedValue() < 1) {
            if (FAILED(fence->SetEventOnCompletion(1, evt))) {
                break;
            }
            WaitForSingleObject(evt, 2000);
        }
        ok = (fence->GetCompletedValue() >= 1);

        if (ok && anyReadback && readbackBuf) {
            void* rbMapped = nullptr;
            D3D12_RANGE rbRange{0, static_cast<SIZE_T>(count) * kMinimapTexBytes};
            if (SUCCEEDED(readbackBuf->Map(0, &rbRange, &rbMapped)) && rbMapped) {
                const auto* srcBytes = static_cast<const uint8_t*>(rbMapped);
                for (size_t i = 0; i < count; ++i) {
                    if (items[i].readbackOut) {
                        std::memcpy(items[i].readbackOut, srcBytes + i * kMinimapTexBytes, kMinimapTexBytes);
                    }
                }
                D3D12_RANGE emptyWrite{0, 0};
                readbackBuf->Unmap(0, &emptyWrite);
            } else {
                ok = false;
            }
        }
    } while (false);

    if (evt) CloseHandle(evt);
    if (fence) fence->Release();
    if (readbackBuf) readbackBuf->Release();
    if (uploadBuf) uploadBuf->Release();
    if (cmdList) cmdList->Release();
    if (alloc) alloc->Release();
    if (queue) queue->Release();
    return ok;
}

const uint8_t* GetStyleMaskBc7(MinimapTexStyle style, bool isMask) {
    if (style == TEX_STYLE_CIRCLE_EXPANDED) {
        if (isMask) {
            static uint8_t s_circleMask[kMinimapTexBytes];
            static bool s_built = false;
            if (!s_built) {
                EncodeBc7Mode6Circle128(s_circleMask, true, 0.975f, 0.992f);
                s_built = true;
            }
            return s_circleMask;
        } else {
            static uint8_t s_circleBg[kMinimapTexBytes];
            static bool s_built = false;
            if (!s_built) {
                EncodeBc7Mode6Circle128(s_circleBg, false, 0.975f, 0.995f);
                s_built = true;
            }
            return s_circleBg;
        }
    }
    if (style == TEX_STYLE_SQUARE) {
        if (isMask) {
            static uint8_t s_sqMask[kMinimapTexBytes];
            static bool s_built = false;
            if (!s_built) {
                EncodeBc7Mode6Square128(s_sqMask, true);
                s_built = true;
            }
            return s_sqMask;
        } else {
            static uint8_t s_sqBg[kMinimapTexBytes];
            static bool s_built = false;
            if (!s_built) {
                EncodeBc7Mode6Square128(s_sqBg, false);
                s_built = true;
            }
            return s_sqBg;
        }
    }
    if (isMask) {
        return g_hasVanillaMask ? g_vanillaMaskBc7 : nullptr;
    }
    return g_hasVanillaBg ? g_vanillaBgBc7 : nullptr;
}

ID3D12Resource* SafeResolveTrackTextureResource(uintptr_t exeBase,
                                                void* minimapMaskElem,
                                                void* cachedCmuiTex,
                                                D3D12_RESOURCE_DESC* outDesc) {
    if (!outDesc || (!cachedCmuiTex && (!exeBase || !minimapMaskElem))) return nullptr;
    __try {
        void* cmuiTex = cachedCmuiTex;
        if (!cmuiTex) {
            auto fnGetTex = reinterpret_cast<FnRectGetTexture>(exeBase + kRvaRectGetTexture);
            cmuiTex = fnGetTex(minimapMaskElem, "miniMapTexture");
        }
        if (!cmuiTex) return nullptr;

        uint32_t w = 0, h = 0;
        void* d3d12Tex = ExtractCandidateD3d12Tex(cmuiTex, 64u, 4096u, &w, &h);
        if (!d3d12Tex) return nullptr;

        ID3D12Resource* res = *reinterpret_cast<ID3D12Resource* const*>(
            reinterpret_cast<uintptr_t>(d3d12Tex) + kOffD3d12TexResource);
        if (!IsReadablePtr(res, 8)) return nullptr;

        D3D12_RESOURCE_DESC desc = res->GetDesc();
        if (desc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D ||
            desc.DepthOrArraySize != 1 ||
            desc.Width != w ||
            desc.Height != h) {
            return nullptr;
        }
        *outDesc = desc;
        return res;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

DXGI_FORMAT MapTypelessToConcreteFormat(DXGI_FORMAT fmt) {
    switch (fmt) {
        case DXGI_FORMAT_R8G8B8A8_TYPELESS:    return DXGI_FORMAT_R8G8B8A8_UNORM;
        case DXGI_FORMAT_B8G8R8A8_TYPELESS:    return DXGI_FORMAT_B8G8R8A8_UNORM;
        case DXGI_FORMAT_B8G8R8X8_TYPELESS:    return DXGI_FORMAT_B8G8R8X8_UNORM;
        case DXGI_FORMAT_R8_TYPELESS:          return DXGI_FORMAT_R8_UNORM;
        case DXGI_FORMAT_R8G8_TYPELESS:        return DXGI_FORMAT_R8G8_UNORM;
        case DXGI_FORMAT_R10G10B10A2_TYPELESS: return DXGI_FORMAT_R10G10B10A2_UNORM;
        case DXGI_FORMAT_R16G16B16A16_TYPELESS:return DXGI_FORMAT_R16G16B16A16_FLOAT;
        default:                               return fmt;
    }
}

float HalfToFloat(uint16_t h) {
    const uint32_t sign = (static_cast<uint32_t>(h & 0x8000u)) << 16;
    const uint32_t exp  = (h >> 10) & 0x1Fu;
    const uint32_t mant = h & 0x03FFu;
    uint32_t bits = 0;
    if (exp == 0) {
        if (mant == 0) {
            bits = sign;
        } else {
            uint32_t m = mant;
            int e = -14;
            while ((m & 0x0400u) == 0) {
                m <<= 1;
                --e;
            }
            m &= 0x03FFu;
            bits = sign | (static_cast<uint32_t>(e + 127) << 23) | (m << 13);
        }
    } else if (exp == 31) {
        bits = sign | 0x7F800000u | (mant << 13);
    } else {
        bits = sign | ((exp + 112u) << 23) | (mant << 13);
    }
    float f = 0.0f;
    std::memcpy(&f, &bits, sizeof(f));
    return f;
}

bool ScanTrackTightPixelBounds(const uint8_t* data, UINT w, UINT h, UINT rowPitch, DXGI_FORMAT fmt,
                               uint32_t* outXMin, uint32_t* outXMax,
                               uint32_t* outYMin, uint32_t* outYMax,
                               bool* outUnsupported) {
    *outUnsupported = false;
    uint32_t xMin = w, xMax = 0, yMin = h, yMax = 0;

    auto recordPixel = [&](uint32_t x, uint32_t y) {
        if (x < xMin) xMin = x;
        if (x > xMax) xMax = x;
        if (y < yMin) yMin = y;
        if (y > yMax) yMax = y;
    };

    switch (fmt) {
    case DXGI_FORMAT_R8G8B8A8_UNORM:
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
    case DXGI_FORMAT_B8G8R8A8_UNORM:
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
    case DXGI_FORMAT_B8G8R8X8_UNORM:
    case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB: {
        const int chCount = (fmt == DXGI_FORMAT_B8G8R8X8_UNORM || fmt == DXGI_FORMAT_B8G8R8X8_UNORM_SRGB) ? 3 : 4;
        const int bg[4] = { data[0], data[1], data[2], data[3] };
        for (uint32_t y = 0; y < h; ++y) {
            const uint8_t* row = data + static_cast<size_t>(y) * rowPitch;
            for (uint32_t x = 0; x < w; ++x) {
                const uint8_t* p = row + static_cast<size_t>(x) * 4;
                for (int c = 0; c < chCount; ++c) {
                    if (std::abs(static_cast<int>(p[c]) - bg[c]) > 16) {
                        recordPixel(x, y);
                        break;
                    }
                }
            }
        }
        break;
    }
    case DXGI_FORMAT_R8_UNORM:
    case DXGI_FORMAT_A8_UNORM: {
        const int bg = data[0];
        for (uint32_t y = 0; y < h; ++y) {
            const uint8_t* row = data + static_cast<size_t>(y) * rowPitch;
            for (uint32_t x = 0; x < w; ++x) {
                if (std::abs(static_cast<int>(row[x]) - bg) > 16) {
                    recordPixel(x, y);
                }
            }
        }
        break;
    }
    case DXGI_FORMAT_R8G8_UNORM: {
        const int bg0 = data[0], bg1 = data[1];
        for (uint32_t y = 0; y < h; ++y) {
            const uint8_t* row = data + static_cast<size_t>(y) * rowPitch;
            for (uint32_t x = 0; x < w; ++x) {
                const uint8_t* p = row + static_cast<size_t>(x) * 2;
                if (std::abs(static_cast<int>(p[0]) - bg0) > 16 ||
                    std::abs(static_cast<int>(p[1]) - bg1) > 16) {
                    recordPixel(x, y);
                }
            }
        }
        break;
    }
    case DXGI_FORMAT_R10G10B10A2_UNORM: {
        uint32_t bgWord = 0;
        std::memcpy(&bgWord, data, 4);
        const int bg0 = static_cast<int>(bgWord & 0x3FFu);
        const int bg1 = static_cast<int>((bgWord >> 10) & 0x3FFu);
        const int bg2 = static_cast<int>((bgWord >> 20) & 0x3FFu);
        const int bg3 = static_cast<int>((bgWord >> 30) & 0x3u);
        for (uint32_t y = 0; y < h; ++y) {
            const uint8_t* row = data + static_cast<size_t>(y) * rowPitch;
            for (uint32_t x = 0; x < w; ++x) {
                uint32_t px = 0;
                std::memcpy(&px, row + static_cast<size_t>(x) * 4, 4);
                const int c0 = static_cast<int>(px & 0x3FFu);
                const int c1 = static_cast<int>((px >> 10) & 0x3FFu);
                const int c2 = static_cast<int>((px >> 20) & 0x3FFu);
                const int c3 = static_cast<int>((px >> 30) & 0x3u);
                if (std::abs(c0 - bg0) > 64 || std::abs(c1 - bg1) > 64 ||
                    std::abs(c2 - bg2) > 64 || c3 != bg3) {
                    recordPixel(x, y);
                }
            }
        }
        break;
    }
    case DXGI_FORMAT_R16G16B16A16_UNORM: {
        uint16_t bg[4]{};
        std::memcpy(bg, data, 8);
        for (uint32_t y = 0; y < h; ++y) {
            const uint8_t* row = data + static_cast<size_t>(y) * rowPitch;
            for (uint32_t x = 0; x < w; ++x) {
                uint16_t p[4]{};
                std::memcpy(p, row + static_cast<size_t>(x) * 8, 8);
                for (int c = 0; c < 4; ++c) {
                    if (std::abs(static_cast<int>(p[c]) - static_cast<int>(bg[c])) > 4096) {
                        recordPixel(x, y);
                        break;
                    }
                }
            }
        }
        break;
    }
    case DXGI_FORMAT_R16G16B16A16_FLOAT: {
        uint16_t bgRaw[4]{};
        std::memcpy(bgRaw, data, 8);
        const float bgF[4] = {
            HalfToFloat(bgRaw[0]), HalfToFloat(bgRaw[1]),
            HalfToFloat(bgRaw[2]), HalfToFloat(bgRaw[3])
        };
        for (uint32_t y = 0; y < h; ++y) {
            const uint8_t* row = data + static_cast<size_t>(y) * rowPitch;
            for (uint32_t x = 0; x < w; ++x) {
                uint16_t p[4]{};
                std::memcpy(p, row + static_cast<size_t>(x) * 8, 8);
                for (int c = 0; c < 4; ++c) {
                    if (std::fabs(HalfToFloat(p[c]) - bgF[c]) > 0.06f) {
                        recordPixel(x, y);
                        break;
                    }
                }
            }
        }
        break;
    }
    default:
        *outUnsupported = true;
        return false;
    }

    if (xMax < xMin + 16 || yMax < yMin + 16) {
        return false;
    }
    *outXMin = xMin;
    *outXMax = xMax;
    *outYMin = yMin;
    *outYMax = yMax;
    return true;
}

} // namespace

bool EnsureMinimapTextureStyle(uintptr_t exeBase, void* minimapElem, HudMinimapType type) {
    if (!exeBase || !minimapElem) return false;
    std::lock_guard<std::mutex> lock(g_patchMutex);

    const MinimapTexStyle targetStyle = ToTexStyle(type);
    if (targetStyle == TEX_STYLE_DEFAULT &&
        g_patchedMaskRes == nullptr && g_patchedBgRes == nullptr) {
        return true; // vanilla untouched: zero GPU work
    }

    static bool s_loggedNoDevice = false;
    auto* dev = static_cast<ID3D12Device*>(GetGameD3D12Device());
    if (!dev) {
        if (!s_loggedNoDevice) {
            s_loggedNoDevice = true;
            LogWarn("[MinimapCircle] No captured ID3D12Device; cannot patch minimap textures yet.");
        }
        return false;
    }
    s_loggedNoDevice = false;

    void* maskElem = SafeFindChild(exeBase, minimapElem, "minimap_mask");
    void* bgElem   = SafeFindChild(exeBase, minimapElem, "minimap_bg");

    static bool s_loggedMissingElems = false;
    if ((!maskElem || !bgElem) && !s_loggedMissingElems) {
        s_loggedMissingElems = true;
        LogWarn("[MinimapCircle] FindChild on minimap=%p: minimap_mask=%p minimap_bg=%p",
                minimapElem, maskElem, bgElem);
    }

    DXGI_FORMAT maskFmt = DXGI_FORMAT_BC7_UNORM;
    DXGI_FORMAT bgFmt   = DXGI_FORMAT_BC7_UNORM;
    ID3D12Resource* maskRes = maskElem ? SafeResolveRectDiffuse128Resource(exeBase, maskElem, &maskFmt) : nullptr;
    ID3D12Resource* bgRes   = bgElem   ? SafeResolveRectDiffuse128Resource(exeBase, bgElem,   &bgFmt)   : nullptr;
    if (maskRes && maskRes == bgRes) {
        LogWarn("[MinimapCircle] mask and backdrop resolved to the same resource %p; skipping.",
                static_cast<void*>(maskRes));
        maskRes = bgRes = nullptr;
    }

    const MinimapTexStyle curMaskStyle = (maskRes && maskRes == g_patchedMaskRes) ? g_appliedMaskStyle : TEX_STYLE_DEFAULT;
    const MinimapTexStyle curBgStyle   = (bgRes   && bgRes   == g_patchedBgRes)   ? g_appliedBgStyle   : TEX_STYLE_DEFAULT;
    if (maskRes && maskRes != g_vanillaMaskRes) g_hasVanillaMask = false;
    if (bgRes   && bgRes   != g_vanillaBgRes)   g_hasVanillaBg   = false;

    bool maskReady = (maskRes != nullptr && curMaskStyle == targetStyle);
    bool bgReady   = (bgRes   != nullptr && curBgStyle   == targetStyle);

    UploadItem pending[2]{};
    bool pendingIsMask[2]{};
    bool capturedMask[2]{};
    size_t pendingCount = 0;

    if (maskRes && !maskReady) {
        const uint8_t* data = GetStyleMaskBc7(targetStyle, true);
        if (data) {
            uint8_t* rb = (targetStyle != TEX_STYLE_DEFAULT && !g_hasVanillaMask) ? g_vanillaMaskBc7 : nullptr;
            pending[pendingCount] = { maskRes, maskFmt, data, rb };
            pendingIsMask[pendingCount] = true;
            capturedMask[pendingCount] = (rb != nullptr);
            ++pendingCount;
        } else {
            maskReady = true; // no captured vanilla bytes for this resource -> already vanilla
        }
    }

    if (bgRes && !bgReady) {
        const uint8_t* data = GetStyleMaskBc7(targetStyle, false);
        if (data) {
            uint8_t* rb = (targetStyle != TEX_STYLE_DEFAULT && !g_hasVanillaBg) ? g_vanillaBgBc7 : nullptr;
            pending[pendingCount] = { bgRes, bgFmt, data, rb };
            pendingIsMask[pendingCount] = false;
            capturedMask[pendingCount] = (rb != nullptr);
            ++pendingCount;
        } else {
            bgReady = true;
        }
    }

    if (pendingCount > 0) {
        if (UploadBc7128Batch(dev, pending, pendingCount)) {
            for (size_t i = 0; i < pendingCount; ++i) {
                if (pendingIsMask[i]) {
                    if (capturedMask[i]) {
                        g_vanillaMaskRes = pending[i].dstRes;
                        g_hasVanillaMask = true;
                    }
                    g_patchedMaskRes = pending[i].dstRes;
                    g_appliedMaskStyle = targetStyle;
                    maskReady = true;
                    LogInfo("[MinimapCircle] Applied '%s' to minimap_mask.tga (res=%p, fmt=%u).",
                            TexStyleName(targetStyle), static_cast<void*>(pending[i].dstRes),
                            static_cast<unsigned>(pending[i].fmt));
                } else {
                    if (capturedMask[i]) {
                        g_vanillaBgRes = pending[i].dstRes;
                        g_hasVanillaBg = true;
                    }
                    g_patchedBgRes = pending[i].dstRes;
                    g_appliedBgStyle = targetStyle;
                    bgReady = true;
                    LogInfo("[MinimapCircle] Applied '%s' to minimap.tga backdrop (res=%p, fmt=%u).",
                            TexStyleName(targetStyle), static_cast<void*>(pending[i].dstRes),
                            static_cast<unsigned>(pending[i].fmt));
                }
            }
        } else {
            LogWarn("[MinimapCircle] Failed to upload %zu minimap GPU texture(s) for style '%s'.",
                    pendingCount, TexStyleName(targetStyle));
        }
    }

    const bool needMask = (maskElem != nullptr);
    const bool needBg   = (bgElem   != nullptr);
    return (!needMask || maskReady) && (!needBg || bgReady);
}

bool QueryMinimapTrackTightUvBounds(uintptr_t exeBase,
                                    void* minimapMaskElem,
                                    void* cachedCmuiTex,
                                    MinimapTrackUvBounds* outBounds) {
    if (!outBounds) return false;
    *outBounds = MinimapTrackUvBounds{};
    std::lock_guard<std::mutex> lock(g_patchMutex);

    auto* dev = static_cast<ID3D12Device*>(GetGameD3D12Device());
    if (!dev) return false;

    D3D12_RESOURCE_DESC desc{};
    ID3D12Resource* res = SafeResolveTrackTextureResource(exeBase, minimapMaskElem, cachedCmuiTex, &desc);
    if (!res) return false;

    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    UINT64 totalBytes = 0;
    dev->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, nullptr, nullptr, &totalBytes);

    if (totalBytes == 0 || totalBytes > 64ULL * 1024ULL * 1024ULL ||
        footprint.Footprint.Width < 64 || footprint.Footprint.Height < 64) {
        return false;
    }

    const DXGI_FORMAT fmt = MapTypelessToConcreteFormat(footprint.Footprint.Format);

    ID3D12CommandQueue* queue = nullptr;
    ID3D12CommandAllocator* alloc = nullptr;
    ID3D12GraphicsCommandList* cmdList = nullptr;
    ID3D12Resource* readbackBuf = nullptr;
    ID3D12Fence* fence = nullptr;
    HANDLE evt = nullptr;
    bool ok = false;
    bool unsupported = false;
    uint32_t xMin = 0, xMax = 0, yMin = 0, yMax = 0;

    do {
        D3D12_COMMAND_QUEUE_DESC qd{};
        qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        qd.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
        if (FAILED(dev->CreateCommandQueue(&qd, __uuidof(ID3D12CommandQueue), reinterpret_cast<void**>(&queue)))) {
            break;
        }
        if (FAILED(dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                                               __uuidof(ID3D12CommandAllocator),
                                               reinterpret_cast<void**>(&alloc)))) {
            break;
        }
        if (FAILED(dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc, nullptr,
                                          __uuidof(ID3D12GraphicsCommandList),
                                          reinterpret_cast<void**>(&cmdList)))) {
            break;
        }

        D3D12_HEAP_PROPERTIES rbProps{};
        rbProps.Type = D3D12_HEAP_TYPE_READBACK;
        rbProps.CreationNodeMask = 1;
        rbProps.VisibleNodeMask = 1;

        D3D12_RESOURCE_DESC bufDesc{};
        bufDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        bufDesc.Width = totalBytes;
        bufDesc.Height = 1;
        bufDesc.DepthOrArraySize = 1;
        bufDesc.MipLevels = 1;
        bufDesc.Format = DXGI_FORMAT_UNKNOWN;
        bufDesc.SampleDesc.Count = 1;
        bufDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

        if (FAILED(dev->CreateCommittedResource(&rbProps, D3D12_HEAP_FLAG_NONE, &bufDesc,
                                                D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                __uuidof(ID3D12Resource),
                                                reinterpret_cast<void**>(&readbackBuf)))) {
            break;
        }

        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = res;
        barrier.Transition.Subresource = 0;
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
        cmdList->ResourceBarrier(1, &barrier);

        D3D12_TEXTURE_COPY_LOCATION srcLoc{};
        srcLoc.pResource = res;
        srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        srcLoc.SubresourceIndex = 0;

        D3D12_TEXTURE_COPY_LOCATION dstLoc{};
        dstLoc.pResource = readbackBuf;
        dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        dstLoc.PlacedFootprint = footprint;
        dstLoc.PlacedFootprint.Offset = 0;
        dstLoc.PlacedFootprint.Footprint.Format = fmt;

        cmdList->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);

        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        cmdList->ResourceBarrier(1, &barrier);

        if (FAILED(cmdList->Close())) {
            break;
        }
        if (FAILED(dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, __uuidof(ID3D12Fence), reinterpret_cast<void**>(&fence)))) {
            break;
        }
        evt = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!evt) {
            break;
        }

        ID3D12CommandList* lists[1] = { cmdList };
        queue->ExecuteCommandLists(1, lists);
        if (FAILED(queue->Signal(fence, 1))) {
            break;
        }
        if (fence->GetCompletedValue() < 1) {
            if (FAILED(fence->SetEventOnCompletion(1, evt))) {
                break;
            }
            WaitForSingleObject(evt, 2000);
        }
        if (fence->GetCompletedValue() < 1) {
            break;
        }

        void* mapped = nullptr;
        D3D12_RANGE rbRange{0, static_cast<SIZE_T>(totalBytes)};
        if (SUCCEEDED(readbackBuf->Map(0, &rbRange, &mapped)) && mapped) {
            ok = ScanTrackTightPixelBounds(static_cast<const uint8_t*>(mapped),
                                           footprint.Footprint.Width,
                                           footprint.Footprint.Height,
                                           footprint.Footprint.RowPitch,
                                           fmt,
                                           &xMin, &xMax, &yMin, &yMax,
                                           &unsupported);
            D3D12_RANGE emptyWrite{0, 0};
            readbackBuf->Unmap(0, &emptyWrite);
        }
    } while (false);

    if (evt) CloseHandle(evt);
    if (fence) fence->Release();
    if (readbackBuf) readbackBuf->Release();
    if (cmdList) cmdList->Release();
    if (alloc) alloc->Release();
    if (queue) queue->Release();

    if (unsupported) {
        static uint32_t s_lastUnsupportedFmt = 0;
        if (s_lastUnsupportedFmt != static_cast<uint32_t>(fmt)) {
            s_lastUnsupportedFmt = static_cast<uint32_t>(fmt);
            LogWarn("[MinimapCircle] Unsupported miniMapTexture format %u for tight UV readback.",
                    static_cast<unsigned>(fmt));
        }
        return false;
    }

    if (!ok) return false;

    const float fw = static_cast<float>(footprint.Footprint.Width);
    const float fh = static_cast<float>(footprint.Footprint.Height);
    outBounds->uMin = static_cast<float>(xMin) / fw;
    outBounds->uMax = static_cast<float>(xMax + 1u) / fw;
    outBounds->vMin = static_cast<float>(yMin) / fh;
    outBounds->vMax = static_cast<float>(yMax + 1u) / fh;
    outBounds->valid = true;

    static void* s_lastLoggedRes = nullptr;
    if (s_lastLoggedRes != res) {
        s_lastLoggedRes = res;
        LogInfo("[MinimapCircle] Detected miniMapTexture tight UV bounds: tex=%ux%u fmt=%u px=(%u..%u, %u..%u) uv=(%.3f..%.3f, %.3f..%.3f)",
                footprint.Footprint.Width, footprint.Footprint.Height, static_cast<unsigned>(fmt),
                xMin, xMax, yMin, yMax,
                outBounds->uMin, outBounds->uMax, outBounds->vMin, outBounds->vMax);
    }
    return true;
}

} // namespace glmod
