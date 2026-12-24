#pragma once
#include <filesystem>
#include <fstream>
#include <cstdint>
#include <vector>
namespace vox {
class Wave {
  public:
    explicit Wave(const std::filesystem::path &path);
    std::vector<float> read(std::uint64_t count);
    std::uint64_t remaining() const { return remaining_; }

  private:
    std::ifstream in_;
    std::uint64_t remaining_ = 0;
};
} // namespace vox
