#include "hooks/campaign.hpp"

#include <Windows.h>

#include <cstring>
#include <string_view>

#include "logger.hpp"

namespace {
    struct Build {
        DWORD timestamp, size, reset, lookup;
    };
    constexpr Build dx9  {0x633AD3CB, 0x2DF3000, 0x1060E1B, 0x11EB4AA};
    constexpr Build dx11 {0x633AAD20, 0x2E18000, 0x106663B, 0x11F0E3A};

    template<size_t N>
    bool writeCode(BYTE *site, const BYTE (&code)[N]) {
        DWORD old;
        if (!VirtualProtect(site, N, PAGE_EXECUTE_READWRITE, &old))
            return false;
        std::memcpy(site, code, N);
        VirtualProtect(site, N, old, &old);
        FlushInstructionCache(GetCurrentProcess(), site, N);
        return true;
    }

    bool allowReset(BYTE *site) {
        // Skip both final eligibility tests, not the preceding guarded mission lookup.
        // The normal confirmation, cancel and confirmed reset paths remain unchanged.
        constexpr BYTE expected[] {
            0x85, 0xC0, 0x74, 0x0A, 0x83, 0x78, 0x34, 0x03, 0x75, 0x04, 0xB0, 0x01,
            0xEB, 0x02, 0x32, 0xC0, 0x84, 0xDB, 0x0F, 0x84, 0x15, 0x01, 0, 0,
            0x84, 0xC0, 0x0F, 0x84, 0x0D, 0x01, 0, 0, 0x6A, 0x11};
        constexpr DWORD confirm = 173147, denied = 174444;
        if (std::memcmp(site - 16, expected, sizeof(expected)) ||
            std::memcmp(site + 0x26, &confirm, sizeof(confirm)) ||
            std::memcmp(site + 0x133, &denied, sizeof(denied)))
            return false;
        constexpr BYTE jump[] {0xEB, 0x0E};
        return writeCode(site, jump);
    }

    // EBX points at the name field of the matched 12-byte record. The engine
    // normally grants both rewards at registration. Preserve every other flag.
    struct Name {
        DWORD references, length, capacity;
    };
    struct Entry {
        const Name *name;
        BYTE        unlocked;
    };
    static_assert(offsetof(Entry, unlocked) == 4);

    BYTE __fastcall rewardFlag(const Entry *entry) {
        if (entry->unlocked || !entry->name)
            return entry->unlocked;
        const auto name = entry->name;
        const std::string_view key(reinterpret_cast<const char *>(name + 1), name->length);
        return key == "Cannon_Revolver" || key == "ULC_030-Uplay";
    }

    bool offlineRewards(BYTE *site) {
        constexpr BYTE expected[] {
            0x8B, 0x40, 0x68, 0x89, 0x45, 0xF8, 0x8D, 0x58, 0x04, 0x8D, 0x49, 0,
            0x8B, 0x13, 0x85, 0xD2, 0x75, 0x14, 0x39, 0x17, 0x75, 0x1F,
            0x8B, 0x45, 0xF8, 0x8D, 0x14, 0x76, 0x8A, 0x44, 0x90, 0x08,
            0x5E, 0x5B, 0x8B, 0xE5, 0x5D, 0xC3};
        if (std::memcmp(site - 22, expected, sizeof(expected)))
            return false;
        // Replace just the matched-record load with mov ecx,ebx; call rewardFlag.
        BYTE code[] {0x8B, 0xCB, 0xE8, 0, 0, 0, 0, 0x90, 0x90, 0x90};
        const auto offset = reinterpret_cast<ULONG_PTR>(&rewardFlag) -
                            reinterpret_cast<ULONG_PTR>(site + 7);
        std::memcpy(code + 3, &offset, sizeof(offset));
        return writeCode(site, code);
    }
} // namespace

void InstallCampaignOptions(bool resetOutposts, bool rewards) {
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
        log::get()->warn("Campaign: unrecognized engine. Keeping original settings");
        return;
    }
    if (resetOutposts)
        log::get()->info("Reset outposts anytime: {}", allowReset(base + build.reset));
    if (rewards)
        log::get()->info("Offline reward fallback: {}", offlineRewards(base + build.lookup));
}
