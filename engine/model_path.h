#pragma once
#include <string>
namespace vox {
// Returns a canonical UTF-8 path to an ordinary, unlinked file in the real executable's model root.
std::string portableModel(const std::string& supplied);
}
