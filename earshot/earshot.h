#pragma once
#include <array>
#include <cstdint>
#include <string>

namespace vox::earshot {
// Earshot 1.2.2, one recurrent detector per continuous audio stream.
// Constructor loads/validates the official local weights. No network or runtime
// dependencies. predict reads exactly frameSamples normalized PCM floats.
class Detector final {
public:
    static constexpr int sampleRate = 16000;
    static constexpr int frameSamples = 256;
    explicit Detector(const std::string &absoluteUtf8Weights);
    void reset() noexcept;
    float predict(const float *frame);
private:
    std::array<float,705> weights_{};
    std::array<std::int16_t,18560> quantized_{};
    std::array<std::int16_t,128> state_{};
    std::array<float,768> ring_{};
    std::array<float,120> features_{};
    float prev_ = 0;
};
}