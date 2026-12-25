#include "init.hpp"

#include <Windows.h>

#include "config/settings.hpp"
#include "early/cpu.hpp"
#include "early/launch.hpp"
#include "early/system_detection.hpp"
#include "hooks/anisotropic_filtering.hpp"
#include "hooks/campaign.hpp"
#include "hooks/looting.hpp"
#include "hooks/map_challenges.hpp"
#include "hooks/mouse_input.hpp"
#include "logger.hpp"
#include "plugin_info.hpp"

extern "C" IMAGE_DOS_HEADER __ImageBase;

void init::install() {
    wchar_t path[32768];
    auto length = GetModuleFileNameW(nullptr, path, _countof(path));
    if (!length || length >= _countof(path))
        return;
    const auto program = std::filesystem::path(path);
    const auto exe = program.filename();
    const bool original = !_wcsicmp(exe.c_str(), L"farcry3_d3d11.exe") ||
                          !_wcsicmp(exe.c_str(), L"farcry3.exe");
    if (!original)
        return;

    // Engine call sites and shared vtables retain ASI addresses until process exit.
    HMODULE self;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                            reinterpret_cast<LPCWSTR>(&__ImageBase), &self))
        return;
    length = GetModuleFileNameW(self, path, _countof(path));
    if (!length || length >= _countof(path))
        return;
    auto file = std::filesystem::path(path);
    const auto settings = config::read(file.replace_extension(".ini"));
    MEMORYSTATUSEX memory {};
    memory.dwLength = sizeof(memory);
    GlobalMemoryStatusEx(&memory);
    const auto base = reinterpret_cast<const BYTE *>(GetModuleHandleW(nullptr));
    const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS *>(
        base + reinterpret_cast<const IMAGE_DOS_HEADER *>(base)->e_lfanew);
    const bool laa = (nt->FileHeader.Characteristics & IMAGE_FILE_LARGE_ADDRESS_AWARE) != 0;
    if (!laa)
        CleanupRestoredImage(program);
    auto backup = program;
    backup.replace_extension(L"tonka");
    std::error_code error;
    const bool relaunch = settings.largeAddressAware ? !laa :
                          laa && std::filesystem::is_regular_file(backup, error);
    if (settings.logging) {
        log::init(file.replace_extension(relaunch ? ".launcher.log" : ".log").native());
        log::get()->info("{} {} | {} | x86", plugin::output_name, plugin::version::string,
                         exe.string());
        log::get()->info("PID {} | Virtual address space: {} MiB total, {} MiB available",
                         GetCurrentProcessId(), memory.ullTotalVirtual >> 20,
                         memory.ullAvailVirtual >> 20);
        if (settings.largeAddressAware && !relaunch && memory.ullTotalVirtual <= 0x80000000ULL)
            log::get()->warn("LAA: no expanded address space");
        SYSTEM_INFO system {};
        GetSystemInfo(&system);
        log::get()->info("Logical processors: {} | Intro skip: {} | Worker override: {} | 16x AF: {}",
                         system.dwNumberOfProcessors, settings.skipIntro, settings.workers,
                         settings.anisotropicFiltering);
    }
    if (settings.skipIntro || settings.workers || relaunch) {
        if (InstallLaunchOptions(settings, relaunch ? program : std::filesystem::path{}) && relaunch)
            return; // Only the process running Dunia needs engine patches.
    }
    installEngine(settings);
}

void init::installEngine(const config::Settings &settings) {
    InstallCpuFixes(settings.startupFix, settings.smt);
    if (settings.systemDetection)
        InstallSystemDetection();
    InstallGraphicsHooks(settings.anisotropicFiltering, settings.terrain);
    if (settings.unclamp || settings.sensitivity)
        InstallMouseInput(settings.unclamp, settings.sensitivity);
    if (settings.resetOutposts || settings.rewards)
        InstallCampaignOptions(settings.resetOutposts, settings.rewards);
    if (settings.skipLooting)
        InstallSkipLooting();
    if (settings.skipMapCheck)
        InstallMapChallenges();
}
