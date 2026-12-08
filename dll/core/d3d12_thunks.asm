; ABI-transparent x64 forwarding thunks for System32\d3d12.dll exports.
; Each slot index matches ordinal - 99 in g_realD3D12Procs[19].

EXTERN g_realD3D12Procs : QWORD
EXTERN EnsureRealD3D12Loaded : PROC

.code

D3D12_THUNK MACRO procName, slotIdx
procName PROC
    lea rax, g_realD3D12Procs
    mov rax, qword ptr [rax + slotIdx * 8]
    test rax, rax
    jz lazy_load
    jmp rax
lazy_load:
    ; On entry RSP % 16 == 8. Subtract 088h (136) -> RSP % 16 == 0.
    ; [rsp+00h..1Fh] shadow space, [rsp+20h..3Fh] integer args, [rsp+40h..7Fh] xmm0..3.
    sub rsp, 088h
    mov qword ptr [rsp + 20h], rcx
    mov qword ptr [rsp + 28h], rdx
    mov qword ptr [rsp + 30h], r8
    mov qword ptr [rsp + 38h], r9
    movaps xmmword ptr [rsp + 40h], xmm0
    movaps xmmword ptr [rsp + 50h], xmm1
    movaps xmmword ptr [rsp + 60h], xmm2
    movaps xmmword ptr [rsp + 70h], xmm3

    call EnsureRealD3D12Loaded

    mov rcx, qword ptr [rsp + 20h]
    mov rdx, qword ptr [rsp + 28h]
    mov r8,  qword ptr [rsp + 30h]
    mov r9,  qword ptr [rsp + 38h]
    movaps xmm0, xmmword ptr [rsp + 40h]
    movaps xmm1, xmmword ptr [rsp + 50h]
    movaps xmm2, xmmword ptr [rsp + 60h]
    movaps xmm3, xmmword ptr [rsp + 70h]
    add rsp, 088h

    lea rax, g_realD3D12Procs
    mov rax, qword ptr [rax + slotIdx * 8]
    test rax, rax
    jz not_impl
    jmp rax
not_impl:
    mov eax, 080004001h ; E_NOTIMPL
    ret
procName ENDP
ENDM

; Slot 0 = @99 NONAME
D3D12_THUNK Proxy_Ord99,                                         0
; Slot 1 = @100 SetAppCompatStringPointer
D3D12_THUNK Proxy_SetAppCompatStringPointer,                     1
; Slot 2 = @101 D3D12CreateDevice (implemented in d3d12_proxy.cpp)
; Slot 3..18 = @102..@117
D3D12_THUNK Proxy_D3D12GetDebugInterface,                        3
D3D12_THUNK Proxy_D3D12CoreCreateLayeredDevice,                  4
D3D12_THUNK Proxy_D3D12CoreGetLayeredDeviceSize,                 5
D3D12_THUNK Proxy_D3D12CoreRegisterLayers,                       6
D3D12_THUNK Proxy_D3D12CreateRootSignatureDeserializer,          7
D3D12_THUNK Proxy_D3D12CreateVersionedRootSignatureDeserializer, 8
D3D12_THUNK Proxy_D3D12DeviceRemovedExtendedData,                9
D3D12_THUNK Proxy_D3D12EnableExperimentalFeatures,               10
D3D12_THUNK Proxy_D3D12GetInterface,                             11
D3D12_THUNK Proxy_D3D12PIXEventsReplaceBlock,                    12
D3D12_THUNK Proxy_D3D12PIXGetThreadInfo,                         13
D3D12_THUNK Proxy_D3D12PIXNotifyWakeFromFenceSignal,             14
D3D12_THUNK Proxy_D3D12PIXReportCounter,                         15
D3D12_THUNK Proxy_D3D12SerializeRootSignature,                   16
D3D12_THUNK Proxy_D3D12SerializeVersionedRootSignature,          17
D3D12_THUNK Proxy_GetBehaviorValue,                              18

END
