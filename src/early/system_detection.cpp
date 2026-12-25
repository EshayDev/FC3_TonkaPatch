#include "early/system_detection.hpp"

#include <cstdint>
#include <cstring>

#include <algorithm>
#include <compare>
#include <d3d9.h>
#include <intrin.h>
#include <vector>
#include <wrl/client.h>

#include <Windows.h>
#include <dxgi.h>

#include "logger.hpp"

namespace {
    using Microsoft::WRL::ComPtr;
    static_assert(sizeof(void *) == 4 && sizeof(D3DCAPS9) == 0x130);

    // FC3's Gear ABI uses MS x86 __thiscall, not FC4's x64 layouts. Only
    // model the slots and public fields accessed by the two checked builds.
    struct Mode {
        void *unused;
        DWORD width, height, bits, hz;
        auto  operator<=>(const Mode &) const = default;
    };

    struct Output {
        virtual ~Output() = default;
        virtual Mode *getMode(unsigned index) {
            return index < modes.size() ? &modes[index] : nullptr;
        }
        std::vector<Mode> modes;
    };

#pragma pack(push, 4)
    struct Adapter {
        virtual ~Adapter() = default;
        virtual const char *getName() { return name; }
        virtual void       *unusedSampling(unsigned) { return nullptr; }
        virtual Output     *getOutput(unsigned index) { return index ? nullptr : &output; }

        DWORD         reserved[2] {};
        DWORD         vendor {}, family {}, model {}, linked {};
        D3DCAPS9     *caps {};
        Mode          current {};
        DWORD         padding {};
        std::uint64_t vram {};
        char          name[128] {};
        D3DCAPS9      storage {};
        Output        output;
    };

    struct Graphics {
        virtual ~Graphics() = default;
        virtual Adapter *getAdapter(unsigned index) { return index ? nullptr : &adapter; }
        virtual int      screens() { return GetSystemMetrics(SM_CMONITORS); }
        virtual void     resolution(int *width, int *height) {
            *width  = GetSystemMetrics(SM_CXSCREEN);
            *height = GetSystemMetrics(SM_CYSCREEN);
        }

        DWORD   major = 11, minor = 0;
        bool    flag {};
        Adapter adapter;
    };
#pragma pack(pop)

    struct Cpu {
        void         *unused;
        std::uint64_t hz;
        DWORD         logical, cores, packages, vendor;
    };
    struct Memory {
        DWORD         type;
        std::uint64_t bytes;
    };
    struct Network {
        DWORD available, bandwidth;
    };
    struct OS {
        DWORD version, servicePack;
        bool  is64;
    };

    struct Hardware {
        virtual ~Hardware() = default;
        virtual Cpu      *getCpu() { return &cpu; }
        virtual void     *unusedDisks() { return nullptr; }
        virtual Memory   *getMemory() { return &memory; }
        virtual Network  *getNetwork() { return &network; }
        virtual OS       *getOS() { return &os; }
        virtual Graphics *getGraphics() { return &graphics; }
        Cpu               cpu {};
        Memory            memory {};
        Network           network {};
        OS                os {};
        Graphics          graphics;
    };

    // Dunia resolves and stores this singleton but rates presets itself.
    struct Score {
        virtual ~Score() = default;
        virtual float get(unsigned, unsigned, float *confidence) {
            if (confidence)
                *confidence = 0;
            return 0;
        }
        virtual void compute(unsigned, unsigned) {}
        float        scores[2] {}, confidenceLevels[2] {};
    };

    static_assert(offsetof(Cpu, cores) == 0x14 && offsetof(Cpu, vendor) == 0x1C);
    static_assert(offsetof(Memory, bytes) == 8 && sizeof(Mode) == 0x14);
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Winvalid-offsetof"
    static_assert(offsetof(Adapter, vendor) == 0xC && offsetof(Adapter, family) == 0x10);
    static_assert(offsetof(Adapter, caps) == 0x1C && offsetof(Adapter, vram) == 0x38);
    static_assert(offsetof(Graphics, major) == 4 && offsetof(Graphics, flag) == 0xC);
#pragma clang diagnostic pop

    bool readSystem(Hardware &hw) {
        MEMORYSTATUSEX memory {};
        memory.dwLength = sizeof(memory);
        if (!GlobalMemoryStatusEx(&memory))
            return false;
        hw.memory.bytes = memory.ullTotalPhys;
        SYSTEM_INFO info {};
        GetNativeSystemInfo(&info);
        hw.os.is64 = info.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64 ||
                     info.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64;
        int regs[4] {};
        __cpuid(regs, 0);
        char vendor[12];
        memcpy(vendor, &regs[1], 4);
        memcpy(vendor + 4, &regs[3], 4);
        memcpy(vendor + 8, &regs[2], 4);
        hw.cpu.vendor = !memcmp(vendor, "GenuineIntel", 12)   ? 4
                        : !memcmp(vendor, "AuthenticAMD", 12) ? 1
                                                              : 0;
        DWORD mhz = 0, size = sizeof(mhz);
        if (!RegGetValueW(HKEY_LOCAL_MACHINE,
                          L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
                          L"~MHz",
                          RRF_RT_REG_DWORD,
                          nullptr,
                          &mhz,
                          &size))
            hw.cpu.hz = mhz * 1'000'000ULL;

        DWORD bytes = 0;
        GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &bytes);
        std::vector<BYTE> buffer(bytes);
        if (!bytes || !GetLogicalProcessorInformationEx(
                          RelationProcessorCore,
                          reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buffer.data()),
                          &bytes))
            return false;
        for (DWORD offset = 0; offset < bytes;) {
            auto entry =
                reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buffer.data() + offset);
            if (!entry->Size || entry->Size > bytes - offset)
                return false;
            ++hw.cpu.cores;
            offset += entry->Size;
        }
        return hw.cpu.cores != 0;
    }

    struct Library {
        HMODULE handle;
        ~Library() {
            if (handle)
                FreeLibrary(handle);
        }
    };

    bool readDisplay(Adapter &adapter, bool dx9) {
        Library dxgi {LoadLibraryW(L"dxgi.dll")};
        auto    createFactory = dxgi.handle ? reinterpret_cast<decltype(&CreateDXGIFactory)>(
                                                  GetProcAddress(dxgi.handle, "CreateDXGIFactory"))
                                            : nullptr;
        ComPtr<IDXGIFactory> factory;
        ComPtr<IDXGIAdapter> gpu;
        DXGI_ADAPTER_DESC    desc {};
        if (!createFactory || FAILED(createFactory(IID_PPV_ARGS(&factory))) ||
            FAILED(factory->EnumAdapters(0, &gpu)) || FAILED(gpu->GetDesc(&desc)))
            return false;
        adapter.vendor = desc.VendorId;
        adapter.vram   = desc.DedicatedVideoMemory;
        if (!WideCharToMultiByte(CP_ACP,
                                 0,
                                 desc.Description,
                                 -1,
                                 adapter.name,
                                 sizeof(adapter.name),
                                 nullptr,
                                 nullptr))
            return false;

        if (dx9) {
            Library d3d9 {LoadLibraryW(L"d3d9.dll")};
            auto    create = d3d9.handle ? reinterpret_cast<decltype(&Direct3DCreate9)>(
                                               GetProcAddress(d3d9.handle, "Direct3DCreate9"))
                                         : nullptr;
            ComPtr<IDirect3D9> api;
            if (create)
                api.Attach(create(D3D_SDK_VERSION));
            D3DADAPTER_IDENTIFIER9 id {};
            if (!api || FAILED(api->GetAdapterIdentifier(0, 0, &id)) ||
                id.VendorId != desc.VendorId || id.DeviceId != desc.DeviceId ||
                FAILED(api->GetDeviceCaps(0, D3DDEVTYPE_HAL, &adapter.storage)))
                return false;
            adapter.caps = &adapter.storage;
        }
        DEVMODEW mode {};
        mode.dmSize = sizeof(mode);
        for (DWORD i = 0; EnumDisplaySettingsW(nullptr, i, &mode); ++i) {
            if (mode.dmBitsPerPel == 32)
                adapter.output.modes.push_back({nullptr,
                                                mode.dmPelsWidth,
                                                mode.dmPelsHeight,
                                                mode.dmBitsPerPel,
                                                mode.dmDisplayFrequency});
        }
        auto &modes = adapter.output.modes;
        std::ranges::sort(modes);
        auto duplicates = std::ranges::unique(modes);
        modes.erase(duplicates.begin(), duplicates.end());
        return !modes.empty();
    }

    bool      useDx9;
    Hardware &hardware() {
        static Hardware instance;
        return instance;
    }

    HMODULE WINAPI loadDetector(LPCSTR name) {
        // Probe once, at the original load, never in InitializeASI or DllMain.
        static const bool ready = [] {
            try {
                auto &hw = hardware();
                if (!readSystem(hw) || !readDisplay(hw.graphics.adapter, useDx9)) {
                    log::get()->warn("SystemDetection: enumeration failed. Loading original");
                    return false;
                }
                log::get()->info("SystemDetection: {} cores, {} display modes",
                                 hw.cpu.cores,
                                 hw.graphics.adapter.output.modes.size());
                return true;
            } catch (...) {
                return false;
            }
        }();
        HMODULE self = nullptr;
        if (ready && GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                                        reinterpret_cast<LPCWSTR>(&useDx9),
                                        &self))
            return self; // matched by the engine's FreeLibrary at zero Gear users
        return LoadLibraryA(name);
    }

    bool knownDetector() {
        wchar_t    path[MAX_PATH];
        const auto n = GetModuleFileNameW(nullptr, path, MAX_PATH);
        if (!n || n >= MAX_PATH)
            return false;
        auto leaf = wcsrchr(path, L'\\');
        if (!leaf || wcscpy_s(leaf + 1, MAX_PATH - (leaf + 1 - path), L"systemdetection.dll"))
            return false;
        HANDLE file = CreateFileW(path,
                                  GENERIC_READ,
                                  FILE_SHARE_READ,
                                  nullptr,
                                  OPEN_EXISTING,
                                  FILE_ATTRIBUTE_NORMAL,
                                  nullptr);
        if (file == INVALID_HANDLE_VALUE)
            return false;
        IMAGE_NT_HEADERS32 nt {};
        DWORD              read {};
        const bool match = GetFileSize(file, nullptr) == 1007104 &&
                           SetFilePointer(file, 0x110, nullptr, FILE_BEGIN) == 0x110 &&
                           ReadFile(file, &nt, sizeof(nt), &read, nullptr) && read == sizeof(nt) &&
                           nt.Signature == IMAGE_NT_SIGNATURE &&
                           nt.FileHeader.Machine == IMAGE_FILE_MACHINE_I386 &&
                           nt.FileHeader.TimeDateStamp == 0x50A26C67 &&
                           nt.OptionalHeader.SizeOfImage == 0x15C000;
        CloseHandle(file);
        return match;
    }

    struct Build {
        DWORD timestamp, size, call, name, import, users;
    };
    constexpr Build dx9Build {0x633AD3CB, 0x2DF3000, 0x1625C0F, 0x1F3A524, 0x1BCB0B0, 0x2804AE8};
    constexpr Build dx11Build {0x633AAD20, 0x2E18000, 0x1636B6F, 0x1F5D908, 0x1BE10B0, 0x2829BE0};

    bool redirect(BYTE *base, const Build &build) {
        auto nt = reinterpret_cast<IMAGE_NT_HEADERS32 *>(
            base + reinterpret_cast<IMAGE_DOS_HEADER *>(base)->e_lfanew);
        if (nt->FileHeader.TimeDateStamp != build.timestamp ||
            nt->OptionalHeader.SizeOfImage != build.size ||
            *reinterpret_cast<DWORD *>(base + build.users))
            return false;
        // push "systemdetection.dll"; call [LoadLibraryA]. Redirect only
        // this operand, not other imports or process-wide loader functions.
        auto           call      = base + build.call;
        auto           name      = base + build.name;
        auto           slot      = base + build.import;
        constexpr char symbols[] = "systemdetection.dll\0GetHardwareInstance\0GetScoreInstance";
        if (call[-5] != 0x68 || memcmp(call - 4, &name, 4) || call[0] != 0xFF || call[1] != 0x15 ||
            memcmp(call + 2, &slot, 4) || memcmp(name, symbols, sizeof(symbols)) ||
            *reinterpret_cast<FARPROC *>(slot) !=
                GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryA"))
            return false;
        static auto loader      = &loadDetector;
        auto        replacement = &loader;
        DWORD       old;
        if (!VirtualProtect(call + 2, 4, PAGE_EXECUTE_READWRITE, &old))
            return false;
        memcpy(call + 2, &replacement, 4);
        VirtualProtect(call + 2, 4, old, &old);
        FlushInstructionCache(GetCurrentProcess(), call, 6);
        return true;
    }
} // namespace

extern "C" __declspec(dllexport) void *__cdecl GetHardwareInstance() {
    return &hardware();
}

extern "C" __declspec(dllexport) void *__cdecl GetScoreInstance() {
    static Score score;
    return &score;
}

void InstallSystemDetection() {
    auto dx9  = GetModuleHandleW(L"FC3.dll");
    auto dx11 = GetModuleHandleW(L"FC3_d3d11.dll");
    if (!!dx9 != !!dx11 && !GetModuleHandleW(L"systemdetection.dll") && knownDetector()) {
        useDx9 = dx9 != nullptr;
        if (redirect(reinterpret_cast<BYTE *>(dx9 ? dx9 : dx11), useDx9 ? dx9Build : dx11Build)) {
            log::get()->info("SystemDetection: redirected Gear loader");
            return;
        }
    }
    log::get()->warn("SystemDetection: unrecognized or active detector. Keeping original");
}
