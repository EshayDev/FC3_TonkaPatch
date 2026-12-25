#include "terrain.hpp"

#include <cstring>

#include <new>

namespace {
    enum class Layout { Blend, Bias, Pair };
    struct Variant {
        std::uint64_t id;
        std::size_t   size;
        Layout        layout;
        std::uint32_t correctedChecksum[4];
    };

    // Complete original DXBC IDs (zero-seeded FNV-1). Each fixed output has a
    // precomputed DXBC checksum, verified offline with D3DCompiler and D3D11.
    // clang-format off
    constexpr Variant variants[] = {
        {0x18249E27A6F2929BULL, 10940, Layout::Blend, {0xBC5F9FA1, 0x4985258A, 0x66D52B10, 0x2F478C59}},
        {0x18E05C2ADEB9C03BULL, 11516, Layout::Blend, {0x9BBEDE5A, 0xF0F99329, 0x61D1468D, 0xDC1403E5}},
        {0x1CBFC9070CC0EB9EULL,  8384, Layout::Blend, {0xCF9B4AF6, 0x2646AF0A, 0xCA4073AC, 0xD8E166C3}},
        {0x1E4532F00452B476ULL, 10144, Layout::Blend, {0x0ECFB9AA, 0x25E8B6CC, 0x309D9DF4, 0x2C56D351}},
        {0x233AB6FE8C24A609ULL,  9620, Layout::Blend, {0xFA6C0872, 0xAE9CCB2A, 0xECC4788A, 0x273465CF}},
        {0x24D9B0A2E28AE6EBULL, 10144, Layout::Blend, {0x6869295E, 0x30EFE7E6, 0xE0B9B536, 0xDC32E3A0}},
        {0x255384E6CFE6CF0DULL, 10720, Layout::Blend, {0x7CADBBE3, 0x212FB976, 0xDA3AAB96, 0x00EF56C2}},
        {0x264EABF18206B7A4ULL, 10028, Layout::Blend, {0x14300088, 0x01F3E798, 0x3D7C3DAD, 0xEE113E09}},
        {0x2C4194F74D01F0B7ULL, 10120, Layout::Blend, {0x33F1559C, 0x836C411F, 0x6A4EF2A8, 0x2F9DB5EE}},
        {0x35BB4FBA54258620ULL, 10940, Layout::Blend, {0xDB2F2DB7, 0xA674393D, 0x49AC4173, 0x47B15839}},
        {0x3CACC1EA5C54424DULL,  9560, Layout::Blend, {0xD9D50A83, 0x55BA607F, 0xF8F5E3C9, 0x8831EB87}},
        {0x4D2FB6F512E81638ULL,  8308, Layout::Blend, {0xDF9690DC, 0xEACA5ED3, 0x3026D731, 0x916648B3}},
        {0x5EC2625B34325474ULL, 12228, Layout::Blend, {0xA3C640A8, 0xE27B6995, 0x07513448, 0x9DCE6D16}},
        {0x6D8D37149D5ECCF0ULL, 10696, Layout::Blend, {0x562DB514, 0x7DC48C9F, 0x7B796150, 0xDAF379A7}},
        {0x7ABE721D5FD8EAE7ULL,  8384, Layout::Blend, {0x9FACD370, 0x9399DA72, 0x99820480, 0x12D97FF6}},
        {0x7CB054DA8F1551EBULL,  2248, Layout::Bias , {0x60AEA6C1, 0x0D5444FC, 0xADC93B45, 0x0BA1709F}},
        {0x8A55446D4F02BE83ULL, 11516, Layout::Blend, {0xD03D53C5, 0x162B1485, 0x28991F5D, 0x5274F5E9}},
        {0xAF24B2CA0BBB4365ULL,  8876, Layout::Blend, {0x631645FF, 0xB459EE8C, 0x10AACE79, 0x8424FC94}},
        {0xB3D629D3B2195EB7ULL, 10940, Layout::Blend, {0xD2E88624, 0xD90A842B, 0x3CAFFACB, 0xFD0A5DCD}},
        {0xB47E937FD36FA8A5ULL,  9452, Layout::Blend, {0x80EE6718, 0xD79499FE, 0xE72FBB39, 0xFE78A99D}},
        {0xB68FD9D3AB291CCCULL,  9552, Layout::Blend, {0x5CDED4E7, 0xE263C536, 0x0C3ACA6E, 0x36989229}},
        {0xBAABA0F4B38C8E79ULL, 10720, Layout::Blend, {0xD4023A2E, 0x18879AEB, 0x03692F2F, 0x23D46ACC}},
        {0xC06D84EFA1E037E7ULL, 12092, Layout::Blend, {0x573FD936, 0xB33B091A, 0x98D48D65, 0xC67592AB}},
        {0xC785AED8E2B402C3ULL,  9568, Layout::Blend, {0x57223F34, 0xD501B782, 0x19953243, 0x59AAA36F}},
        {0xDAC0D6C6BF1F0FBCULL,  9568, Layout::Blend, {0x33366538, 0xA5BBA887, 0x801505BB, 0xEDD1A880}},
        {0xDC0835DD49554510ULL, 12824, Layout::Blend, {0x7D5D288A, 0x7FCD0C28, 0x016D06C3, 0x87332A1D}},
        {0xDEC6C15DE0FAB3B4ULL, 10712, Layout::Blend, {0x8F090286, 0x452A767F, 0x42B1E093, 0x206E477E}},
        {0xDF13816F1CEFDF85ULL, 11272, Layout::Blend, {0x1613B157, 0x5EB9F462, 0x2576934B, 0xBC3387C9}},
        {0xEB4EB384FC3E5134ULL, 11308, Layout::Blend, {0x803761DE, 0x75453016, 0xB3C6E2DE, 0xA4353CED}},
        {0xF45D214DE2B882D7ULL,  2884, Layout::Bias , {0xE720B471, 0x976FD2C9, 0x0C534611, 0xD164DDE4}},
        {0xFDE2A2B37FFE1467ULL,  3560, Layout::Pair , {0x8E71717F, 0xD99C4953, 0x10DE9DCE, 0xFBCFB4EB}},
    };
    // clang-format on

    const Variant *Identify(const std::byte *data, std::size_t size) {
        std::uint64_t id = 0;
        for (const auto &variant : variants) {
            if (variant.size != size)
                continue;
            if (!id) {
                for (std::size_t i = 0; i < size; ++i)
                    id = id * 1099511628211ULL ^ std::to_integer<unsigned char>(data[i]);
            }
            if (variant.id == id)
                return &variant;
        }
        return nullptr;
    }

    std::uint32_t Word(const std::byte *p) {
        std::uint32_t value;
        std::memcpy(&value, p, sizeof(value));
        return value;
    }

    bool Change(std::byte *p, float expected, float replacement) {
        if (std::memcmp(p, &expected, sizeof(expected)))
            return false;
        std::memcpy(p, &replacement, sizeof(replacement));
        return true;
    }

    // Offsets are relative to the end of the container, including a fixed STAT
    // trailer. Five blended variants fold the first subtraction into a MAD.
    bool Correct(std::byte *end, Layout layout) {
        const auto scalar = [end](int offset, std::uint32_t instruction, float from, float to) {
            auto p = end - offset;
            return Word(p - 4) == 0x4001 && Word(p - 4 * (instruction >> 24) + 4) == instruction &&
                   Change(p, from, to);
        };
        switch (layout) {
            case Layout::Blend:
                // Change both sides of each interpolation to preserve full detail.
                return (scalar(712, 0x07000000, -0.05f, -0.25f) ||
                        scalar(712, 0x09000032, -0.05f, -0.25f)) &&
                       scalar(676, 0x09000032, 0.05f, 0.25f) &&
                       scalar(588, 0x07000000, -0.24f, -0.50f) &&
                       scalar(552, 0x09000032, 0.24f, 0.50f);
            case Layout::Bias:
                // mad_sat o2.x, ...; mov o2.yzw, l(0, y, ...)
                return scalar(228, 0x0A002032, 0.05f, 0.25f) && Word(end - 224) == 0x08000036 &&
                       Word(end - 212) == 0x4002 && Change(end - 204, 0.24f, 0.50f);
            case Layout::Pair:
                // mov o2.xyz, l(x, y, ...)
                return Word(end - 224) == 0x08000036 && Word(end - 212) == 0x4002 &&
                       Change(end - 208, 0.05f, 0.25f) && Change(end - 204, 0.24f, 0.50f);
        }
        return false;
    }
} // namespace

TerrainShader CorrectTerrainShader(const void *data, std::size_t size) noexcept {
    const auto bytes = static_cast<const std::byte *>(data);
    if (!bytes || size < 52 || std::memcmp(bytes, "DXBC", 4) || Word(bytes + 24) != size ||
        Word(bytes + 28) != 5)
        return {};
    const auto variant = Identify(bytes, size);
    if (!variant)
        return {};
    const auto offset = Word(bytes + 44);
    const auto tail   = variant->layout == Layout::Blend ? 760u : 280u;
    if (size < tail || offset < 52 || offset > size - tail || Word(bytes + 48) != size - 156)
        return {};
    const auto code = bytes + offset;
    if (std::memcmp(code, "SHEX", 4) || Word(code + 8) != 0x50 ||
        Word(code + 4) != size - offset - 164 || Word(code + 12) != Word(code + 4) / 4)
        return {};
    std::unique_ptr<std::byte[]> copy(new (std::nothrow) std::byte[size]);
    if (!copy)
        return {};
    std::memcpy(copy.get(), bytes, size);
    if (!Correct(copy.get() + size, variant->layout))
        return {};
    std::memcpy(copy.get() + 4, variant->correctedChecksum, sizeof(variant->correctedChecksum));
    return {std::move(copy), variant->id};
}
