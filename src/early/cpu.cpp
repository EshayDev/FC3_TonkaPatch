#include "early/cpu.hpp"

#include <bit>
#include <cstring>
#include <vector>

#include <Windows.h>

#include "logger.hpp"

namespace {
    static_assert(sizeof(DWORD_PTR) == 4);

    struct Build {
        DWORD timestamp, size, probe, worker, reset, affinityImport;
    };
    constexpr Build dx9  {0x633AD3CB, 0x2DF3000, 0xC4AC92, 0x6E49DD, 0x6E4B79, 0x1BCB084};
    constexpr Build dx11 {0x633AAD20, 0x2E18000, 0xC511B2, 0x6EB73D, 0x6EB8D9, 0x1BE1084};

    bool patch(BYTE *start, SIZE_T size, auto write) {
        DWORD old;
        if (!VirtualProtect(start, size, PAGE_EXECUTE_READWRITE, &old))
            return false;
        write();
        VirtualProtect(start, size, old, &old);
        FlushInstructionCache(GetCurrentProcess(), start, size);
        return true;
    }

    bool boundProbe(BYTE *site) {
        // SHL masks CL to five bits, so the original TEST ESI,ESI never sees
        // zero. Compare the incremented index instead, keeping the original
        // unsigned mask check at the loop head and affinity restore on exit.
        constexpr BYTE original[] = {0xBE, 1, 0, 0, 0, 0xD3, 0xE6, 0x89, 0x4D, 0xF0,
                                     0x85, 0xF6, 0x0F, 0x85, 0x35, 0xFF, 0xFF, 0xFF};
        constexpr BYTE bounded[] = {
            0x33, 0xF6, 0x46, 0x90, // xor esi,esi; inc esi; nop
            0xD3, 0xE6,             // shl esi,cl
            0x89, 0x4D, 0xF0,       // mov [ebp-10h],ecx
            0x83, 0xF9, 0x20,       // cmp ecx,32
            0x0F, 0x82, 0x35, 0xFF, 0xFF, 0xFF // jb loop
        };
        static_assert(sizeof(original) == sizeof(bounded));
        return !memcmp(site, original, sizeof(original)) &&
               patch(site, sizeof(bounded), [&] { memcpy(site, bounded, sizeof(bounded)); });
    }

    DWORD selectCores(const std::vector<SYSTEM_LOGICAL_PROCESSOR_INFORMATION> &entries,
                      DWORD allowed) {
        DWORD seen = 0, selected = 0;
        for (const auto &entry : entries) {
            if (entry.Relationship != RelationProcessorCore)
                continue;
            if (seen & entry.ProcessorMask)
                return 0;
            seen |= entry.ProcessorMask;
            const DWORD siblings = entry.ProcessorMask & allowed;
            selected |= siblings & (0u - siblings);
        }
        return (seen & allowed) == allowed ? selected : 0;
    }

    DWORD readCores() {
        // A WOW64 mask cannot distinguish high logical IDs folded into its low bits.
        DWORD_PTR process, system;
        if (GetActiveProcessorGroupCount() != 1 || GetActiveProcessorCount(0) > 32 ||
            !GetProcessAffinityMask(GetCurrentProcess(), &process, &system))
            return 0;
        DWORD bytes = 0;
        GetLogicalProcessorInformation(nullptr, &bytes);
        using Entry = SYSTEM_LOGICAL_PROCESSOR_INFORMATION;
        if (!bytes || bytes % sizeof(Entry))
            return 0;
        std::vector<Entry> entries(bytes / sizeof(Entry));
        if (!GetLogicalProcessorInformation(entries.data(), &bytes) ||
            bytes != entries.size() * sizeof(Entry))
            return 0;
        return selectCores(entries, process & system);
    }

    DWORD cores;

    DWORD __fastcall workerMask(DWORD slot) {
        // Keep worker count independent of placement. Reuse cores only after
        // exhausting the available set, including on asymmetrical CPUs.
        DWORD remaining = cores;
        for (DWORD n = slot % std::popcount(cores); n; --n)
            remaining &= remaining - 1;
        return remaining & (0u - remaining);
    }

    bool placeWorkers(BYTE *base, const Build &build) {
        auto worker = base + build.worker;
        auto reset  = base + build.reset;
        auto slot   = base + build.affinityImport;
        constexpr BYTE placement[] = {0x8B, 0x49, 0x14, 0xB8, 1, 0, 0, 0, 0xD3, 0xE0};
        constexpr BYTE restore[] = {0x8B, 0x54, 0x24, 0x0C, 0x52, 0x57, 0xFF, 0x15};
        if (memcmp(worker - 3, placement, sizeof(placement)) ||
            memcmp(reset - 6, restore, sizeof(restore)) || memcmp(reset + 2, &slot, 4) ||
            *reinterpret_cast<FARPROC *>(slot) !=
                GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetProcessAffinityMask"))
            return false;

        cores = readCores();
        if (!cores)
            return false;
        // Both sites share a code page on each supported build. Skip the
        // constructor's system-mask reset, then replace only the single-bit
        // calculation (ECX = slot, EAX = mask). The =off path jumps past it.
        const DWORD delta = reinterpret_cast<DWORD>(&workerMask) -
                            reinterpret_cast<DWORD>(worker + 5);
        return patch(worker, reset + 6 - worker, [&] {
            memset(reset - 6, 0x90, 12);
            worker[0] = 0xE8;
            memcpy(worker + 1, &delta, 4);
            worker[5] = worker[6] = 0x90;
        });
    }
} // namespace

void InstallCpuFixes(bool startup, bool smt) {
    if (!startup && !smt)
        return;
    auto legacy = GetModuleHandleW(L"FC3.dll");
    auto modern = GetModuleHandleW(L"FC3_d3d11.dll");
    auto base   = reinterpret_cast<BYTE *>(legacy ? legacy : modern);
    const auto &build = legacy ? dx9 : dx11;
    if (!!legacy == !!modern) {
        log::get()->warn("CPU: expected one loaded engine");
        return;
    }
    auto nt = reinterpret_cast<IMAGE_NT_HEADERS32 *>(
        base + reinterpret_cast<IMAGE_DOS_HEADER *>(base)->e_lfanew);
    if (nt->FileHeader.TimeDateStamp != build.timestamp ||
        nt->OptionalHeader.SizeOfImage != build.size) {
        log::get()->warn("CPU: unrecognized engine. Skipping CPU fixes");
        return;
    }
    if (startup) {
        if (boundProbe(base + build.probe))
            log::get()->info("CPU: bounded startup probe to 32 logical processors");
        else
            log::get()->warn("CPU: startup probe unchanged");
    }
    if (smt) {
        if (placeWorkers(base, build))
            log::get()->info("SMT: worker core mask {:#010x}", cores);
        else
            log::get()->warn("SMT: unsupported topology or scheduler. Placement unchanged");
    }
}
