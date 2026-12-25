// Adapted from lnx00/game-patches, x86/fc3-patches (MIT).
#include "hooks/mouse_input.hpp"

#include <Windows.h>

#include <cstring>

#include "logger.hpp"

namespace {
    struct Build {
        DWORD timestamp, size, clamp, save, load, scale, minimum, inverse;
    };
    constexpr Build dx9 {0x633AD3CB, 0x2DF3000, 0x19F1467, 0x105D7CB, 0x1416D23,
                         0x207C998, 0x1EF3760, 0x207C754};
    constexpr Build dx11 {0x633AAD20, 0x2E18000, 0x1A04C17, 0x1062FEB, 0x141C5E3,
                          0x20A0AE8, 0x1F16ADC, 0x20A0894};

    bool removeClamp(BYTE *site) {
        constexpr BYTE original[] {0x76, 0x25, 0x0F, 0x2F, 0xC3, 0x72, 0x0C,
                                   0x0F, 0x28, 0xC6, 0xF3, 0x0F, 0x59, 0xC8};
        DWORD old;
        if (std::memcmp(site, original, sizeof(original)) ||
            !VirtualProtect(site, 1, PAGE_EXECUTE_READWRITE, &old))
            return false;
        *site = 0xEB;
        VirtualProtect(site, 1, old, &old);
        FlushInstructionCache(GetCurrentProcess(), site, 1);
        return true;
    }

    bool adjustSlider(BYTE *base, const Build &build) {
        static constexpr float minimum = 0.01f;
        static constexpr float scale   = 0.8f - minimum;
        static constexpr float inverse = 1.f / scale;
        // The menu truncates after multiplying by 100. Bias only the inverse
        // by less than 0.001 slider steps so float rounding cannot lose a tick.
        static constexpr float displayBase = minimum - 0.000001f;
        auto save = base + build.save;
        auto load = base + build.load;
        const auto matches = [base](const BYTE *op, BYTE mode, DWORD rva) {
            const auto address = base + rva;
            return op[0] == 0xD8 && op[1] == mode &&
                   !std::memcmp(op + 2, &address, sizeof(address));
        };
        if (!matches(save, 0x0D, build.scale) || !matches(save + 6, 0x05, build.minimum) ||
            !matches(load, 0x25, build.minimum) || !matches(load + 14, 0x0D, build.inverse))
            return false;

        // Both directions must agree. Acquire both pages before redirecting any
        // x87 operands; the original constants are shared with unrelated code.
        DWORD saveOld, loadOld, ignored;
        if (!VirtualProtect(save, 12, PAGE_EXECUTE_READWRITE, &saveOld))
            return false;
        if (!VirtualProtect(load, 20, PAGE_EXECUTE_READWRITE, &loadOld)) {
            VirtualProtect(save, 12, saveOld, &ignored);
            return false;
        }
        const auto set = [](BYTE *op, const float *value) {
            std::memcpy(op + 2, &value, sizeof(value));
        };
        set(save, &scale);
        set(save + 6, &minimum);
        set(load, &displayBase);
        set(load + 14, &inverse);
        VirtualProtect(load, 20, loadOld, &ignored);
        VirtualProtect(save, 12, saveOld, &ignored);
        FlushInstructionCache(GetCurrentProcess(), save, 12);
        FlushInstructionCache(GetCurrentProcess(), load, 20);
        return true;
    }
} // namespace

void InstallMouseInput(bool unclamp, bool sensitivity) {
    auto engine = GetModuleHandleW(L"FC3_d3d11.dll");
    const auto &build = engine ? dx11 : dx9;
    if (!engine)
        engine = GetModuleHandleW(L"FC3.dll");
    if (!engine)
        return;
    auto base = reinterpret_cast<BYTE *>(engine);
    const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS *>(
        base + reinterpret_cast<IMAGE_DOS_HEADER *>(base)->e_lfanew);
    if (nt->FileHeader.TimeDateStamp != build.timestamp ||
        nt->OptionalHeader.SizeOfImage != build.size) {
        log::get()->warn("Mouse input: unrecognized engine. Keeping original settings");
        return;
    }
    if (unclamp)
        log::get()->info("Disable input clamp: {}", removeClamp(base + build.clamp));
    if (sensitivity)
        log::get()->info("Sensitivity range 0.01-0.8: {}", adjustSlider(base, build));
}
