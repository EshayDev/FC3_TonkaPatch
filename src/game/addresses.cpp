#include "game/addresses.hpp"

#include <cstdint>
#include <cstring>
#include <span>

#include "logger.hpp"

namespace {
    struct Pattern {
        int bytes[64] {};
        size_t size {};

        consteval Pattern(const char *text) {
            auto digit = [](char c) {
                if (c >= '0' && c <= '9')
                    return c - '0';
                if (c >= 'A' && c <= 'F')
                    return c - 'A' + 10;
                throw "Invalid hex digit";
            };
            while (*text) {
                bytes[size++] = text[0] == '?' && text[1] == '?' ? -1 :
                                digit(text[0]) * 16 + digit(text[1]);
                text += 2;
                if (*text && *text++ != ' ')
                    throw "Invalid separator";
            }
            if (!size || bytes[0] < 0)
                throw "Expected a fixed first byte";
        }
    };

    using Section = std::span<BYTE>;

    bool readable(Section section) {
        auto cursor = section.data();
        const auto end = cursor + section.size();
        while (cursor < end) {
            MEMORY_BASIC_INFORMATION region {};
            if (!VirtualQuery(cursor, &region, sizeof(region)) || region.State != MEM_COMMIT ||
                (region.Protect & (PAGE_NOACCESS | PAGE_GUARD)) ||
                !(region.Protect & (PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY |
                                    PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)))
                return false;
            cursor = static_cast<BYTE *>(region.BaseAddress) + region.RegionSize;
        }
        return true;
    }

    BYTE *unique(Section code, const char *name, size_t offset, const Pattern &pattern) {
        BYTE *found = nullptr;
        while (code.size() >= pattern.size) {
            auto site = static_cast<BYTE *>(std::memchr(code.data(), pattern.bytes[0],
                                                       code.size() - pattern.size + 1));
            if (!site)
                break;
            size_t i = 1;
            while (i < pattern.size && (pattern.bytes[i] < 0 || site[i] == pattern.bytes[i]))
                ++i;
            if (i == pattern.size) {
                if (found) {
                    log::get()->warn("Ambiguous engine signature: {}", name);
                    return nullptr;
                }
                found = site + offset;
            }
            code = code.subspan(site - code.data() + 1);
        }
        if (!found)
            log::get()->warn("Missing engine signature: {}", name);
        return found;
    }

    // Decode relocated x86 absolute operands only into the expected PE section.
    BYTE *operand(const BYTE *at, Section section, size_t length = 4) {
        uintptr_t address;
        std::memcpy(&address, at, sizeof(address));
        const auto offset = address - reinterpret_cast<uintptr_t>(section.data());
        return length <= section.size() && offset <= section.size() - length ?
               section.data() + offset : nullptr;
    }

    BYTE *constant(const BYTE *at, Section data, DWORD bits) {
        auto value = operand(at, data);
        return value && !std::memcmp(value, &bits, sizeof(bits)) ? value : nullptr;
    }

    game::Addresses resolve() {
        game::Addresses a {};
        const auto dx9 = GetModuleHandleW(L"FC3.dll");
        const auto dx11 = GetModuleHandleW(L"FC3_d3d11.dll");
        if (!!dx9 == !!dx11)
            return {};
        auto base = reinterpret_cast<BYTE *>(dx9 ? dx9 : dx11);
        auto dos = reinterpret_cast<IMAGE_DOS_HEADER *>(base);
        auto nt = reinterpret_cast<IMAGE_NT_HEADERS32 *>(base + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_I386 ||
            nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC)
            return {};

        Section code, constants, data;
        auto section = IMAGE_FIRST_SECTION(nt);
        for (unsigned i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++section) {
            const auto start = section->VirtualAddress;
            const auto size = section->Misc.VirtualSize;
            if (start >= nt->OptionalHeader.SizeOfImage || size > nt->OptionalHeader.SizeOfImage - start)
                return {};
            Section bytes(base + start, size);
            if (!std::memcmp(section->Name, ".text", 6) && (section->Characteristics & IMAGE_SCN_MEM_EXECUTE))
                code = bytes;
            else if (!std::memcmp(section->Name, ".rdata", 7))
                constants = bytes;
            else if (!std::memcmp(section->Name, ".data", 6))
                data = bytes;
        }
        if (code.empty() || !readable(code))
            return {};
        if (!readable(constants))
            constants = {};
        if (!readable(data))
            data = {};

        a.probe = unique(code, "CPU probe", 0, "BE 01 00 00 00 D3 E6 89 4D F0 85 F6 0F 85 35 FF FF FF");
        a.worker = unique(code, "worker mask", 12, "83 C8 FF EB 0E 8B 4C 24 14 8B 49 14 B8 01 00 00 00 D3 E0 8B 0D");
        a.reset = unique(code, "affinity reset", 6, "8B 54 24 0C 52 57 FF 15 ?? ?? ?? ?? 8D 44 24 24 50 FF 15 ?? ?? ?? ?? 8B 4C 24 38 89 8E 0C 04 00 00");
        if (a.reset)
            a.affinityImport = operand(a.reset + 2, constants);

        a.detectorCall = unique(code, "detector loader", 22, "53 33 DB 56 57 39 1D ?? ?? ?? ?? 0F 85 ?? ?? ?? ?? 68 ?? ?? ?? ?? FF 15 ?? ?? ?? ?? 8B 35 ?? ?? ?? ?? 68 ?? ?? ?? ?? 50 A3");
        if (a.detectorCall) {
            a.users = operand(a.detectorCall - 15, data);
            a.detectorName = operand(a.detectorCall - 4, constants, sizeof("systemdetection.dll\0GetHardwareInstance\0GetScoreInstance"));
            a.loaderImport = operand(a.detectorCall + 2, constants);
        }

        a.clamp = unique(code, "mouse clamp", 0, "76 25 0F 2F C3 72 0C 0F 28 C6 F3 0F 59 C8");
        a.save = unique(code, "sensitivity save", 16, "85 D2 79 06 D8 05 ?? ?? ?? ?? D8 0D ?? ?? ?? ?? D8 0D ?? ?? ?? ?? D8 05 ?? ?? ?? ?? D9 5F 40 E8");
        a.load = unique(code, "sensitivity load", 10, "D9 7D FE D9 41 40 0F B7 45 FE D8 25 ?? ?? ?? ?? 0D 00 0C 00 00 89 45 F8 D8 0D ?? ?? ?? ?? D8 0D");
        // Stock x87 scale, shared minimum and inverse (exact single-precision bits).
        if (a.save && a.load) {
            a.scale = constant(a.save + 2, constants, 0x40199999);
            a.minimum = constant(a.save + 8, constants, 0x3ECCCCCD);
            a.inverse = constant(a.load + 16, constants, 0x3ED55556);
        }

        a.outposts = unique(code, "outpost reset", 16, "85 C0 74 0A 83 78 34 03 75 04 B0 01 EB 02 32 C0 84 DB 0F 84 15 01 00 00 84 C0 0F 84 0D 01 00 00 6A 11");
        if (a.outposts && code.data() + code.size() - a.outposts < 0x137)
            a.outposts = nullptr;
        a.lookup = unique(code, "reward lookup", 22, "8B 40 68 89 45 F8 8D 58 04 8D 49 00 8B 13 85 D2 75 14 39 17 75 1F 8B 45 F8 8D 14 76 8A 44 90 08 5E 5B 8B E5 5D C3");

        // Resolve callees independently so redirected calls cannot become our originals.
        a.syncCall = unique(code, "sync read", 9, "80 7D 18 00 75 23 53 57 56 E8 ?? ?? ?? ?? 8B F8 85 F6 74 0A 8B 06 8B 10 6A 01");
        a.decode = unique(code, "stream decoder", 0, "55 8B EC 8B 4D 08 8B 01 8B 50 14 83 EC 08 53 56 57 FF D2 8B F8 33 C0 33 DB 3B D0 72 0F");
        a.asyncCall = unique(code, "async read", 9, "C6 40 5C 00 8B 48 48 50 51 E8 ?? ?? ?? ?? 8B 55 08 8B 82 C8 00 00 00 8D 4D FC 51 50 E8");
        a.enqueue = unique(code, "read queue", 0, "55 8B EC 83 E4 F8 83 EC 2C 53 56 8B 75 08 57 C7 44 24 10 00 00 00 00 8B 0E 8B 56 04 8B 7E 0C");
        a.mapCall = unique(code, "map challenge check", 4, "85 C0 74 05 E8 ?? ?? ?? ?? 0F 57 C0 33 C0 F3 0F 11 83 C8 01 00 00");
        a.helper = unique(code, "online helper", 0, "55 8B EC 83 EC 08 53 57 8B F8 A1 ?? ?? ?? ?? 8B 40 08 85 C0 74 15 8B 48 10 3B 0D ?? ?? ?? ?? 75 0A 80 78 2C");
        return a;
    }
} // namespace

const game::Addresses &game::addresses() {
    static const auto sites = resolve();
    return sites;
}
