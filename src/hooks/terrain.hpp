#pragma once

#include <cstddef>
#include <cstdint>

#include <memory>

struct TerrainShader {
    std::unique_ptr<std::byte[]> code;
    std::uint64_t                id;
};

TerrainShader CorrectTerrainShader(const void *data, std::size_t size) noexcept;
