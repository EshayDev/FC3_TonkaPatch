#include "anisotropic_filtering.hpp"

#include <d3d11.h>
#include <intrin.h>
#include <mutex>

#include "logger.hpp"

#include "terrain.hpp"

namespace {
    using CreateSampler = HRESULT(STDMETHODCALLTYPE *)(ID3D11Device *,
                                                       const D3D11_SAMPLER_DESC *,
                                                       ID3D11SamplerState **);
    HMODULE                      engine;
    decltype(&D3D11CreateDevice) originalDevice;
    CreateSampler                originalSampler;
    using CreatePixelShader = HRESULT(STDMETHODCALLTYPE *)(
        ID3D11Device *, const void *, SIZE_T, ID3D11ClassLinkage *, ID3D11PixelShader **);
    CreatePixelShader originalPixelShader;
    bool              enableFiltering;
    bool              enableTerrain;

    bool ReplaceSlot(void **slot, void *expected, void *replacement) {
        DWORD old;
        if (!VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &old))
            return false;
        const auto previous = InterlockedCompareExchangePointer(slot, replacement, expected);
        VirtualProtect(slot, sizeof(*slot), old, &old);
        return previous == expected;
    }

    bool FromGame(void *address) {
        HMODULE caller = nullptr;
        return GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                      GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                  reinterpret_cast<LPCWSTR>(address),
                                  &caller) &&
               caller == engine;
    }

    bool NeedsFiltering(const D3D11_SAMPLER_DESC &desc) {
        // Leave clamped screen passes, fixed mip levels and comparison/point filters alone.
        const auto repeats = [](D3D11_TEXTURE_ADDRESS_MODE mode) {
            return mode == D3D11_TEXTURE_ADDRESS_WRAP || mode == D3D11_TEXTURE_ADDRESS_MIRROR;
        };
        return repeats(desc.AddressU) && repeats(desc.AddressV) && desc.MaxLOD >= 1 &&
               desc.MinLOD < desc.MaxLOD &&
               (desc.Filter == D3D11_FILTER_MIN_MAG_MIP_LINEAR ||
                (desc.Filter == D3D11_FILTER_ANISOTROPIC &&
                 desc.MaxAnisotropy < D3D11_REQ_MAXANISOTROPY));
    }

    HRESULT STDMETHODCALLTYPE SamplerHook(ID3D11Device             *device,
                                          const D3D11_SAMPLER_DESC *desc,
                                          ID3D11SamplerState      **out) {
        if (desc && out && NeedsFiltering(*desc) && FromGame(_ReturnAddress())) {
            auto upgraded          = *desc;
            upgraded.Filter        = D3D11_FILTER_ANISOTROPIC;
            upgraded.MaxAnisotropy = D3D11_REQ_MAXANISOTROPY;
            const HRESULT hr       = originalSampler(device, &upgraded, out);
            if (SUCCEEDED(hr)) {
                static std::once_flag first;
                std::call_once(first, [] {
                    log::get()->info("AnisotropicFiltering: created first 16x sampler");
                });
                return hr;
            }
            log::get()->warn("AnisotropicFiltering: 16x failed (0x{:08X}), retrying original",
                             static_cast<DWORD>(hr));
        }
        return originalSampler(device, desc, out);
    }

    HRESULT STDMETHODCALLTYPE PixelShaderHook(ID3D11Device       *device,
                                              const void         *data,
                                              SIZE_T              size,
                                              ID3D11ClassLinkage *linkage,
                                              ID3D11PixelShader **out) {
        if (out && FromGame(_ReturnAddress())) {
            if (auto shader = CorrectTerrainShader(data, size); shader.code) {
                const auto hr = originalPixelShader(device, shader.code.get(), size, linkage, out);
                if (SUCCEEDED(hr)) {
                    log::get()->info("Terrain: corrected {:016x} ({} bytes)", shader.id, size);
                    return hr;
                }
                log::get()->warn("Terrain: {:016x} failed (0x{:08X}), retrying original",
                                 shader.id,
                                 static_cast<DWORD>(hr));
            }
        }
        return originalPixelShader(device, data, size, linkage, out);
    }

    template<typename Method>
    bool HookMethod(void *&slot, Method &original, Method replacement) {
        auto *target = slot;
        auto *hook   = reinterpret_cast<void *>(replacement);
        if (target == hook)
            return true;
        if (!target || (original && target != reinterpret_cast<void *>(original)))
            return false;
        if (!original)
            original = reinterpret_cast<Method>(target);
        return ReplaceSlot(&slot, target, hook);
    }

    HRESULT WINAPI DeviceHook(IDXGIAdapter            *adapter,
                              D3D_DRIVER_TYPE          type,
                              HMODULE                  software,
                              UINT                     flags,
                              const D3D_FEATURE_LEVEL *levels,
                              UINT                     count,
                              UINT                     sdk,
                              ID3D11Device           **device,
                              D3D_FEATURE_LEVEL       *level,
                              ID3D11DeviceContext    **context) {
        const auto hr = originalDevice(adapter,
                                       type,
                                       software,
                                       flags,
                                       levels,
                                       count,
                                       sdk,
                                       device,
                                       level,
                                       context);
        if (SUCCEEDED(hr) && device && *device) {
            // Devices can share the same ID3D11Device table.
            static std::mutex     mutex;
            const std::lock_guard guard(mutex);
            auto                  table = *reinterpret_cast<void ***>(*device);
            if (enableFiltering && !HookMethod(table[23], originalSampler, &SamplerHook))
                log::get()->warn("AnisotropicFiltering: sampler hook unavailable");
            if (enableTerrain && !HookMethod(table[15], originalPixelShader, &PixelShaderHook))
                log::get()->warn("Terrain: pixel shader hook unavailable");
        }
        return hr;
    }

    bool HookDevice() {
        // Only replace Dunia's resolved D3D11CreateDevice import, never another plugin's hook.
        const auto target = GetProcAddress(GetModuleHandleW(L"d3d11.dll"), "D3D11CreateDevice");
        if (!target)
            return false;
        auto base = reinterpret_cast<BYTE *>(engine);
        auto nt   = reinterpret_cast<IMAGE_NT_HEADERS *>(
            base + reinterpret_cast<IMAGE_DOS_HEADER *>(base)->e_lfanew);
        const auto &imports = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
        if (!imports.VirtualAddress)
            return false;
        auto module = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR *>(base + imports.VirtualAddress);
        for (; module->Name; ++module) {
            if (_stricmp(reinterpret_cast<const char *>(base + module->Name), "d3d11.dll"))
                continue;
            auto slots = reinterpret_cast<void **>(base + module->FirstThunk);
            for (; *slots; ++slots) {
                if (*slots != reinterpret_cast<void *>(target))
                    continue;
                originalDevice =
                    reinterpret_cast<decltype(originalDevice)>(reinterpret_cast<void *>(target));
                return ReplaceSlot(slots,
                                   reinterpret_cast<void *>(target),
                                   reinterpret_cast<void *>(&DeviceHook));
            }
        }
        return false;
    }
} // namespace

void InstallGraphicsHooks(bool filtering, bool terrain) {
    if (!filtering && !terrain)
        return;
    engine = GetModuleHandleW(L"FC3_d3d11.dll");
    if (!engine)
        return;
    enableFiltering = filtering;
    enableTerrain   = terrain;
    if (HookDevice())
        log::get()->info("Graphics: hooked D3D11CreateDevice (filtering={}, terrain={})",
                         filtering,
                         terrain);
    else
        log::get()->warn("Graphics: D3D11CreateDevice hook unavailable");
}
