#pragma once

namespace glmod {

// Returns the game's ID3D12Device* captured from Proxy_D3D12CreateDevice (non-owning; do not Release).
void* GetGameD3D12Device();

} // namespace glmod
