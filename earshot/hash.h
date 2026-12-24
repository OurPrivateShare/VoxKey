#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
namespace vox::earshot {
std::array<std::uint8_t,32> sha256(const std::uint8_t *data,std::size_t size);
}