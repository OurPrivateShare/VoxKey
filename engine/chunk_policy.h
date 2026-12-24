#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>
namespace vox {
struct ChunkPolicy {
    std::uint64_t limit; // samples, including portable memory ceiling
    bool preferPauses;
};
ChunkPolicy chunkPolicy(int maxAudioMs,bool nativeLongForm,bool streaming,bool enabled,bool earshot);
std::size_t pauseCut(const std::vector<float>& pcm,const ChunkPolicy& policy,bool earshot);
}
