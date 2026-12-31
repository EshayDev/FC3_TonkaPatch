// Adapted from lnx00/game-patches, x86/fc3-patches (MIT).
#include "hooks/mouse_input.hpp"

#include <Windows.h>

#include <cstring>

#include "game/addresses.hpp"
#include "logger.hpp"

namespace {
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

    bool adjustSlider(const game::Addresses &sites) {
        auto save = sites.save;
        auto load = sites.load;
        const auto matches = [](const BYTE *op, BYTE mode, const BYTE *address) {
            return address && op[0] == 0xD8 && op[1] == mode &&
                   !std::memcmp(op + 2, &address, sizeof(address));
        };
        if (!save || !load || !matches(save, 0x0D, sites.scale) ||
            !matches(save + 6, 0x05, sites.minimum) || !matches(load, 0x25, sites.minimum) ||
            !matches(load + 14, 0x0D, sites.inverse))
            return false;
        static constexpr float minimum = 0.01f;
        static constexpr float scale   = 0.8f - minimum;
        static constexpr float inverse = 1.f / scale;
        // The menu truncates after multiplying by 100. Bias only the inverse
        // by less than 0.001 slider steps so float rounding cannot lose a tick.
        static constexpr float displayBase = minimum - 0.000001f;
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
    const auto &sites = game::addresses();
    if (unclamp)
        log::get()->info("Disable input clamp: {}", sites.clamp && removeClamp(sites.clamp));
    if (sensitivity)
        log::get()->info("Sensitivity range 0.01-0.8: {}", adjustSlider(sites));
}
