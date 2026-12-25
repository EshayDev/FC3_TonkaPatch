#include "early/launch.hpp"

#include <string>
#include <cstring>
#include <fstream>
#include <vector>

#include <Windows.h>

#include "init.hpp"
#include "logger.hpp"

namespace {
    using RunGame = bool (*)(HINSTANCE, const char *);
    RunGame  runGame;
    config::Settings optionsConfig;
    std::filesystem::path originalProgram;

    using Path = std::filesystem::path;
    using Image = std::vector<BYTE>;

    Image readImage(const Path &file) {
        std::ifstream input(file, std::ios::binary | std::ios::ate);
        const std::streamoff size = input.tellg();
        if (size < static_cast<std::streamoff>(sizeof(IMAGE_DOS_HEADER)) || size > 16 * 1024 * 1024)
            return {};
        Image bytes(static_cast<size_t>(size));
        if (!input.seekg(0).read(reinterpret_cast<char *>(bytes.data()), size))
            return {};
        return bytes;
    }

    // A mapped EXE cannot be overwritten. Prepare its replacement first, then
    // move the running image aside. Neither rename may clobber an existing file.
    bool swapImage(const Path &program, const Path &aside, const Path &replacement) {
        if (!MoveFileExW(program.c_str(), aside.c_str(), MOVEFILE_WRITE_THROUGH))
            return false;
        if (MoveFileExW(replacement.c_str(), program.c_str(), MOVEFILE_WRITE_THROUGH))
            return true;
        const auto error = GetLastError();
        if (!MoveFileExW(aside.c_str(), program.c_str(), MOVEFILE_WRITE_THROUGH))
            log::get()->error("LAA: rename rollback failed ({})", GetLastError());
        SetLastError(error);
        return false;
    }

    bool stageImage(const Path &stage, const Image &image) {
        HANDLE file = CreateFileW(stage.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                  FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            return false;
        DWORD written = 0;
        const bool ok = WriteFile(file, image.data(), static_cast<DWORD>(image.size()), &written,
                                  nullptr) && written == image.size() && FlushFileBuffers(file);
        CloseHandle(file);
        if (ok && readImage(stage) == image)
            return true;
        DeleteFileW(stage.c_str());
        return false;
    }

    bool toggleFlag(Image &current, bool enable) {
        if (current.empty())
            return false;
        IMAGE_DOS_HEADER dos;
        std::memcpy(&dos, current.data(), sizeof(dos));
        if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 0 ||
            static_cast<size_t>(dos.e_lfanew) + sizeof(IMAGE_NT_HEADERS32) > current.size())
            return false;
        IMAGE_NT_HEADERS32 nt;
        std::memcpy(&nt, current.data() + dos.e_lfanew, sizeof(nt));
        if (nt.Signature != IMAGE_NT_SIGNATURE || nt.FileHeader.Machine != IMAGE_FILE_MACHINE_I386 ||
            nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC ||
            (nt.FileHeader.Characteristics & IMAGE_FILE_DLL) ||
            bool(nt.FileHeader.Characteristics & IMAGE_FILE_LARGE_ADDRESS_AWARE) == enable)
            return false;

        current[dos.e_lfanew + offsetof(IMAGE_NT_HEADERS32, FileHeader) +
                offsetof(IMAGE_FILE_HEADER, Characteristics)] ^= IMAGE_FILE_LARGE_ADDRESS_AWARE;
        return true;
    }

    bool handoff() {
        const bool enable = optionsConfig.largeAddressAware;
        auto backup = originalProgram;
        backup.replace_extension(L"tonka");
        auto next = readImage(originalProgram);
        if (!toggleFlag(next, enable))
            return false;
        auto stage = originalProgram;
        stage.replace_extension(L"tonka.new");
        auto old = originalProgram;
        old.replace_extension(L"tonka.old");
        std::wstring command = GetCommandLineW();
        if (enable) {
            if (!stageImage(stage, next)) {
                log::get()->warn("LAA: could not stage a verified executable");
                return false;
            }
        } else if (readImage(backup) != next) {
            log::get()->warn("LAA: backup does not match this build. Not restoring");
            return false;
        }
        const auto &aside = enable ? backup : old;
        const auto &replacement = enable ? stage : backup;
        if (!swapImage(originalProgram, aside, replacement)) {
            const auto error = GetLastError();
            if (enable)
                DeleteFileW(stage.c_str());
            log::get()->warn("LAA: cannot switch executable ({}). No existing backup overwritten", error);
            return false;
        }
        STARTUPINFOW startup {};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION child {};
        if (!CreateProcessW(originalProgram.c_str(), command.data(), nullptr, nullptr, FALSE,
                            0, nullptr, nullptr, &startup, &child)) {
            const auto error = GetLastError();
            const bool reverted = swapImage(originalProgram, replacement, aside);
            if (enable && reverted)
                DeleteFileW(stage.c_str());
            log::get()->warn("LAA: relaunch failed ({}). Rollback: {}", error, reverted);
            return false;
        }
        CloseHandle(child.hThread);
        log::get()->info("LAA: {} executable. Restarted PID {}", enable ? "patched" : "restored",
                         child.dwProcessId);
        // Release the mapped .old image so the restored process can clean it up.
        if (!enable) {
            CloseHandle(child.hProcess);
            return true;
        }
        // Keep the original launcher alive for clients tracking its lifetime.
        WaitForSingleObject(child.hProcess, INFINITE);
        DWORD status = 0;
        GetExitCodeProcess(child.hProcess, &status);
        CloseHandle(child.hProcess);
        log::get()->info("LAA: game exit {:#010x}", status);
        // Never restart after a gameplay crash.
        return true;
    }

    bool launch(HINSTANCE instance, const char *arguments) {
        if (!originalProgram.empty()) {
            if (handoff())
                return true;
            init::installEngine(optionsConfig);
        }
        const auto skipIntro = optionsConfig.skipIntro;
        const auto jobThreads = optionsConfig.workers;
        // Only Dunia should see this switch, not the launcher or other plugins.
        std::string options = arguments ? arguments : "";
        if (skipIntro && (" " + options + " ").find(" -skipintro ") == std::string::npos) {
            options += " -skipintro";
            log::get()->info("SkipIntro: calling RunGame with -skipintro");
        }
        // Dunia subtracts the request from the detected processor count.
        // Never exceed that count or overwrite an explicit launch argument.
        if (jobThreads) {
            SYSTEM_INFO system {};
            GetSystemInfo(&system);
            if (options.find("-threadcount=") != std::string::npos) {
                log::get()->info("JobThreads: keeping explicit -threadcount argument");
            } else if (jobThreads >= system.dwNumberOfProcessors) {
                log::get()->info("JobThreads: keeping native count on {} logical processors",
                                 system.dwNumberOfProcessors);
            } else {
                options += " -threadcount=" + std::to_string(jobThreads);
                log::get()->info("JobThreads: requesting {} scheduler workers", jobThreads);
            }
        }
        log::get()->info("Entering RunGame");
        const bool result = runGame(instance, options.c_str());
        log::get()->info("RunGame returned {}", result);
        return result;
    }

    bool installRunGame() {
        // Replace the launcher's imported function pointer, not the engine's entry code.
        auto base = reinterpret_cast<BYTE *>(GetModuleHandleW(nullptr));
        auto nt   = reinterpret_cast<IMAGE_NT_HEADERS *>(
            base + reinterpret_cast<IMAGE_DOS_HEADER *>(base)->e_lfanew);
        const auto &imports = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
        if (!imports.VirtualAddress)
            return false;
        auto module = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR *>(base + imports.VirtualAddress);
        for (; module->Name; ++module) {
            auto name = reinterpret_cast<const char *>(base + module->Name);
            if (_stricmp(name, "FC3.dll") && _stricmp(name, "FC3_d3d11.dll"))
                continue;
            constexpr auto symbol = "?RunGame@@YA_NPAUHINSTANCE__@@PBD@Z";
            const auto target = GetProcAddress(GetModuleHandleA(name), symbol);
            if (!target || !module->OriginalFirstThunk)
                return false;
            auto names = reinterpret_cast<IMAGE_THUNK_DATA *>(base + module->OriginalFirstThunk);
            auto slots = reinterpret_cast<IMAGE_THUNK_DATA *>(base + module->FirstThunk);
            for (; names->u1.AddressOfData; ++names, ++slots) {
                if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal))
                    continue;
                auto entry =
                    reinterpret_cast<IMAGE_IMPORT_BY_NAME *>(base + names->u1.AddressOfData);
                if (strcmp(entry->Name, symbol))
                    continue;
                auto &slot = slots->u1.Function;
                if (slot != reinterpret_cast<ULONG_PTR>(target))
                    return false;
                DWORD old;
                if (!VirtualProtect(&slot, sizeof(slot), PAGE_READWRITE, &old))
                    return false;
                runGame = reinterpret_cast<RunGame>(slot);
                slot    = reinterpret_cast<ULONG_PTR>(&launch);
                VirtualProtect(&slot, sizeof(slot), old, &old);
                return true;
            }
        }
        return false;
    }
} // namespace

void CleanupRestoredImage(const std::filesystem::path &program) {
    auto old = program;
    old.replace_extension(L"tonka.old");
    if (GetFileAttributesW(old.c_str()) == INVALID_FILE_ATTRIBUTES)
        return;
    auto expected = readImage(program);
    if (!toggleFlag(expected, true) || readImage(old) != expected)
        return;
    // The parent may still be exiting. Never remove a mismatched file.
    for (int i = 0; i < 20; ++i) {
        if (DeleteFileW(old.c_str()))
            return;
        const auto error = GetLastError();
        if (error != ERROR_ACCESS_DENIED && error != ERROR_SHARING_VIOLATION)
            return;
        Sleep(10);
    }
}

bool InstallLaunchOptions(const config::Settings &settings, const std::filesystem::path &original) {
    originalProgram = original;
    optionsConfig = settings;
    if (installRunGame()) {
        log::get()->debug("Launch: hooked RunGame import");
        return true;
    }
    log::get()->warn("Launch: RunGame import unavailable");
    return false;
}
