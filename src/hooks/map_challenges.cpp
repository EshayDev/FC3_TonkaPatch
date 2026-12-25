#include "hooks/map_challenges.hpp"

#include <cstring>
#include <Windows.h>

#include "logger.hpp"

namespace {
    struct Build {
        DWORD timestamp, imageSize, call, helper;
    };

    constexpr Build dx9  {0x633AD3CB, 0x2DF3000, 0x106D006, 0x1161F70};
    constexpr Build dx11 {0x633AAD20, 0x2E18000, 0x1072826, 0x11678C0};

    bool skipAutomaticCheck(BYTE *base, const Build &build) {
        const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS *>(
            base + reinterpret_cast<const IMAGE_DOS_HEADER *>(base)->e_lfanew);
        if (nt->FileHeader.TimeDateStamp != build.timestamp ||
            nt->OptionalHeader.SizeOfImage != build.imageSize)
            return false;

        // OnSwitchMode(Challenges): test eax,eax; jz +5; call online check; xorps; xor eax,eax.
        // Always take the no-owner continuation. Other users of the helper remain intact.
        auto call = base + build.call;
        constexpr BYTE before[] {0x85, 0xC0, 0x74, 0x05, 0xE8};
        constexpr BYTE after[]  {0x0F, 0x57, 0xC0, 0x33, 0xC0};
        DWORD displacement;
        std::memcpy(&displacement, call + 1, sizeof(displacement));
        if (std::memcmp(call - 4, before, sizeof(before)) ||
            std::memcmp(call + 5, after, sizeof(after)) ||
            displacement != build.helper - build.call - 5)
            return false;

        auto branch = call - 2;
        DWORD old;
        if (!VirtualProtect(branch, 1, PAGE_EXECUTE_READWRITE, &old))
            return false;
        *branch = 0xEB;
        VirtualProtect(branch, 1, old, &old);
        FlushInstructionCache(GetCurrentProcess(), branch, 1);
        return true;
    }
} // namespace

void InstallMapChallenges() {
    auto engine = GetModuleHandleW(L"FC3_d3d11.dll");
    const auto &build = engine ? dx11 : dx9;
    if (!engine)
        engine = GetModuleHandleW(L"FC3.dll");
    if (engine && skipAutomaticCheck(reinterpret_cast<BYTE *>(engine), build))
        log::get()->info("MapChallenges: disabled automatic service check");
    else
        log::get()->warn("MapChallenges: unknown build or modified code. Keeping original check");
}
