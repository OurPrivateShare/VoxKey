#pragma once
#include <functional>
#include <istream>
#include <string>
namespace vox {
using BatchJob =
    std::function<void(const std::string &id, const std::string &file, bool pcm, std::istream &body)>;
void serve(std::istream &input, const BatchJob &job);
} // namespace vox
