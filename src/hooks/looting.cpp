#include "hooks/looting.hpp"

#include <Windows.h>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

#include "logger.hpp"

namespace {
    namespace fs = std::filesystem;

    struct Asset {
        const wchar_t *name;
        uint64_t key;
        DWORD offset, packed, size;
        uint64_t packedHash, xmlHash;
    };

    // The complete stock fingerprints cover the group membership, sink, and request 41.
    // multicommon contains identical XML and LZO bytes, but at different DAT offsets.
    constexpr Asset healing {L"healing.gosm.xml", 0x216B13F631F65C3D, 1386770335, 3051, 46854,
                             0x867512E0F09CB359, 0xBAAED533F1F4A509};
    constexpr Asset interactions {L"interactions.gosm.xml", 0x3643A2363F10AE23, 1387245359, 9496,
                                  186300, 0x62F108E80EE246D4, 0xB8F3CAB132F1F059};

    uint64_t fingerprint(std::string_view bytes) {
        uint64_t hash = 14695981039346656037ULL;
        for (unsigned char byte : bytes)
            hash = (hash ^ byte) * 1099511628211ULL;
        return hash;
    }

    bool stockPair(const fs::path &data) {
        const auto campaign = data / L"worlds" / L"fc3_main" / L"fc3_main.fat";
        const auto multi = data / L"worlds" / L"multicommon" / L"multicommon.fat";
        const auto loose = data / L"engine/scripts/game/objects/pawn/statemachine";
        if (fs::exists(loose / healing.name) || fs::exists(loose / interactions.name))
            return false;

        // Check both before publishing either hook. Refuse even a one-file override in
        // another archive: otherwise one handler could disappear or fire twice.
        std::ifstream dat(data / L"worlds/fc3_main/fc3_main.dat", std::ios::binary);
        bool found = false;
        for (const auto &file : fs::recursive_directory_iterator(data)) {
            const auto &path = file.path();
            if (_wcsicmp(path.extension().c_str(), L".fat") || !_wcsicmp(path.c_str(), multi.c_str()))
                continue;
            const bool main = !_wcsicmp(path.c_str(), campaign.c_str());
            std::ifstream fat(path, std::ios::binary);
            const auto length = file.file_size();
            if (length > 64 * 1024 * 1024)
                return false;
            std::string bytes(static_cast<size_t>(length), '\0');
            if (!fat.read(bytes.data(), static_cast<std::streamsize>(length)))
                return false;
            if (main && (bytes.size() < 24 || std::memcmp(bytes.data(), "2TAF\x09\0\0\0", 8)))
                return false;
            for (auto asset : {&healing, &interactions}) {
                const std::string_view key(reinterpret_cast<const char *>(&asset->key), 8);
                const auto pos = bytes.find(key);
                if (!main) {
                    if (pos != std::string::npos)
                        return false;
                    continue;
                }
                if (pos == std::string::npos || pos < 24 || (pos - 24) % 20 ||
                    bytes.size() - pos < 20 || bytes.find(key, pos + 1) != std::string::npos)
                    return false;
                const DWORD entry[] {asset->size * 4 + 1, asset->offset / 4,
                                     asset->packed | (asset->offset << 30)};
                if (std::memcmp(bytes.data() + pos + 8, entry, sizeof(entry)))
                    return false;
                std::string packed(asset->packed, '\0');
                if (!dat.seekg(asset->offset).read(packed.data(), asset->packed) ||
                    fingerprint(packed) != asset->packedHash)
                    return false;
            }
            found |= main;
        }
        return found;
    }

    // Reclaim indentation in the groups immediately before AllowHeal's first sink.
    // Insert after try-heal without moving any subsequent data or resizing the stream.
    void addLoot(char *xml) {
        constexpr std::string_view event =
            R"(<Event Name="Loot" Type="CGOStateEventFCXPawn" Start="0" End="100" Signal="start_loot">)"
            R"(<Parameter Name="alwaysTrigger" Value="0" />)"
            R"(<Parameter Name="triggerOnce" Value="0" />)"
            R"(<Parameter Name="triggeredOnEnd" Value="0" />)"
            R"(<Parameter Name="triggeredOnBegin" Value="0" />)"
            R"(<Parameter Name="requestType" Value="41" /></Event>)";
        char compact[15281 - 11958];
        size_t used = 0;
        bool indent = true;
        for (const char c : std::string_view(xml + 11958, sizeof(compact))) {
            if (indent && c == ' ')
                continue;
            compact[used++] = c;
            indent = c == '\n';
        }
        if (used + event.size() > sizeof(compact))
            return;
        std::memcpy(compact + used, event.data(), event.size());
        used += event.size();
        std::memset(compact + used, ' ', sizeof(compact) - used);
        std::memcpy(xml + 11958, compact, sizeof(compact));
    }

    // +08 is the mutable cursor. +10 and +18 retain the absolute DAT range after reads.
    struct ArchiveStream {
        DWORD reserved[4];
        uint64_t start, end;
        void *archive;
        DWORD size, compression;
    };
    struct MemoryStream {
        void *vtable;
        char *bytes;
    };
    struct Request {
        DWORD reserved[8];
        char *bytes;
        DWORD unknown;
        ArchiveStream *stream;
        DWORD padding[5];
        DWORD status, packed;
    };
    static_assert(offsetof(ArchiveStream, size) == 0x24 && offsetof(Request, status) == 0x40);

    void transform(const ArchiveStream *stream, char *bytes) {
        if (!stream || !bytes || stream->compression != 1)
            return;
        for (auto asset : {&healing, &interactions}) {
            if (stream->size != asset->size || stream->start != asset->offset ||
                stream->end != asset->offset + asset->packed ||
                fingerprint({bytes, asset->size}) != asset->xmlHash)
                continue;
            if (asset == &healing)
                addLoot(bytes);
            else {
                // Blank only the idle group's start_loot -> Loot_Holster sink.
                std::memset(bytes + 2771, ' ', 2919 - 2771);
            }
            if (auto logger = log::get())
                logger->info("SkipLooting: applied {} change",
                             asset == &healing ? "direct loot request" : "animation bypass");
            return;
        }
    }

    using Decode = MemoryStream *(__stdcall *)(ArchiveStream *, DWORD, DWORD);
    using Enqueue = void (__stdcall *)(void *, Request *);
    Decode decodeStream;
    Enqueue enqueue;

    MemoryStream *__stdcall readFile(ArchiveStream *stream, DWORD size, DWORD compression) {
        auto result = decodeStream(stream, size, compression);
        if (result)
            transform(stream, result->bytes);
        return result;
    }

    void __stdcall completeRead(void *queue, Request *request) {
        // The worker marks failed inflations with -2 before posting to the completion queue.
        if (request->status != 0xFFFFFFFE && request->stream &&
            request->packed == request->stream->end - request->stream->start)
            transform(request->stream, request->bytes);
        enqueue(queue, request);
    }

    struct Build {
        DWORD timestamp, size, syncCall, decode, asyncCall, enqueue;
    };
    constexpr Build dx9 {0x633AD3CB, 0x2DF3000, 0x177BDB3, 0x177B350, 0x160CB61, 0xC4D4F0};
    constexpr Build dx11 {0x633AAD20, 0x2E18000, 0x178CD43, 0x178C2E0, 0x161DAA1, 0xC53A10};

    bool install(BYTE *base, const Build &build) {
        const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS *>(
            base + reinterpret_cast<const IMAGE_DOS_HEADER *>(base)->e_lfanew);
        if (nt->FileHeader.TimeDateStamp != build.timestamp ||
            nt->OptionalHeader.SizeOfImage != build.size)
            return false;
        auto sync = base + build.syncCall;
        auto async = base + build.asyncCall;
        constexpr BYTE syncArgs[] {0x75, 0x23, 0x53, 0x57, 0x56, 0xE8};
        constexpr BYTE asyncArgs[] {0xC6, 0x40, 0x5C, 0, 0x8B, 0x48, 0x48, 0x50, 0x51, 0xE8};
        const DWORD syncRel = build.decode - build.syncCall - 5;
        const DWORD asyncRel = build.enqueue - build.asyncCall - 5;
        if (std::memcmp(sync - 5, syncArgs, sizeof(syncArgs)) ||
            std::memcmp(async - 9, asyncArgs, sizeof(asyncArgs)) ||
            std::memcmp(sync + 1, &syncRel, 4) || std::memcmp(async + 1, &asyncRel, 4))
            return false;

        DWORD oldSync, oldAsync, unused;
        if (!VirtualProtect(sync, 5, PAGE_EXECUTE_READWRITE, &oldSync))
            return false;
        const bool ready = VirtualProtect(async, 5, PAGE_EXECUTE_READWRITE, &oldAsync) != 0;
        if (ready) {
            decodeStream = reinterpret_cast<Decode>(base + build.decode);
            enqueue = reinterpret_cast<Enqueue>(base + build.enqueue);
            const DWORD a = reinterpret_cast<DWORD>(readFile) - reinterpret_cast<DWORD>(sync + 5);
            const DWORD b = reinterpret_cast<DWORD>(completeRead) - reinterpret_cast<DWORD>(async + 5);
            std::memcpy(sync + 1, &a, 4);
            std::memcpy(async + 1, &b, 4);
            VirtualProtect(async, 5, oldAsync, &unused);
            FlushInstructionCache(GetCurrentProcess(), async, 5);
            FlushInstructionCache(GetCurrentProcess(), sync, 5);
        }
        VirtualProtect(sync, 5, oldSync, &unused);
        return ready;
    }
} // namespace

void InstallSkipLooting() {
    auto engine = GetModuleHandleW(L"FC3_d3d11.dll");
    const auto &build = engine ? dx11 : dx9;
    if (!engine)
        engine = GetModuleHandleW(L"FC3.dll");
    wchar_t path[32768];
    const auto length = GetModuleFileNameW(nullptr, path, _countof(path));
    try {
        if (engine && length && length < _countof(path) &&
            stockPair(fs::path(path).parent_path().parent_path() / L"data_win32") &&
            install(reinterpret_cast<BYTE *>(engine), build)) {
            log::get()->info("SkipLooting: hooked campaign state machine reads");
            return;
        }
    } catch (const std::exception &e) {
        log::get()->warn("SkipLooting: {}", e.what());
    }
    log::get()->warn("SkipLooting: unsupported engine or conflicting assets. Keeping original loot");
}
