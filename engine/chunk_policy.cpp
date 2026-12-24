#include "chunk_policy.h"
#include <algorithm>
#include <cmath>
#include <limits>
namespace vox {
ChunkPolicy chunkPolicy(int maxAudioMs,bool nativeLongForm,bool streaming,bool enabled,bool earshot){
    std::uint64_t limit=60*16000ULL;
    if(maxAudioMs>0)limit=std::min(limit,static_cast<std::uint64_t>(maxAudioMs)*16);
    const bool pause=enabled&&!nativeLongForm&&!streaming;
    if(pause)limit=std::min<std::uint64_t>(limit,40*16000ULL);
    // Stateful Earshot may prepend up to 450 ms of held pre-roll. Reserve
    // that much inside a native enforced input bound instead of losing data.
    if(earshot&&maxAudioMs>0&&limit>32000)limit-=29*256;
    if(earshot&&limit>=256)limit=limit/256*256;
    return{limit,pause};
}
std::size_t pauseCut(const std::vector<float>& pcm,const ChunkPolicy& policy,bool earshot){
    if(!policy.preferPauses||pcm.size()<=32000)return pcm.size();
    // About 30 seconds for quality-oriented optional long audio cuts; stay
    // inside a tighter model limit. This energy-based pause search is a
    // bounded deterministic approximation (not the Handy VAD score planner).
    constexpr std::size_t rate=16000, frame=160;
    const auto target=std::min(pcm.size()-frame,30*rate);
    const auto low=std::max(rate,target>5*rate?target-5*rate:target-rate/2);
    const auto high=std::min(pcm.size()-frame,target+5*rate);
    if(low>high)return pcm.size();
    double best=std::numeric_limits<double>::infinity();
    std::size_t split=pcm.size();
    for(std::size_t j=low;j<=high;j+=frame){
        double energy=0;
        for(std::size_t k=0;k<frame;++k){
            const double sample=pcm[j+k];energy+=sample*sample;
        }
        // Among similarly quiet frames, prefer a boundary near target.
        const auto dist=std::abs(static_cast<double>(j)-static_cast<double>(target));
        const auto score=(energy+1e-9)*(1.0+dist/static_cast<double>(5*rate));
        if(score<best){best=score;split=j+frame/2;}
    }
    if(earshot)split=split/256*256;
    return split;
}
}
