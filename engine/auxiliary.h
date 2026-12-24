#pragma once
#include <memory>
#include <string>
#include <vector>
namespace vox {
class Auxiliary {
  public:
    Auxiliary(const std::string &backend,const std::string &vad, const std::string &langid, int threads,bool live,int langidSeconds);
    ~Auxiliary();
    // Empty output is a valid silence result, not an ASR failure.
    void extractSpeech(std::vector<float> &pcm);
    void filterLive(std::vector<float>& pcm,bool finish);
    std::string detect(const std::vector<float> &pcm, const std::vector<std::string> &allowed);

  private:
    struct Impl;
    std::unique_ptr<Impl> d_;
};
} // namespace vox
