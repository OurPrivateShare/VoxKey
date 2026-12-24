#include "wave.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <stdexcept>
namespace {
std::uint32_t u32(const unsigned char *p) {
    return p[0] | (std::uint32_t(p[1]) << 8) | (std::uint32_t(p[2]) << 16) | (std::uint32_t(p[3]) << 24);
}
int u16(const unsigned char *p) { return p[0] | (int(p[1]) << 8); }
void exact(std::istream &f, unsigned char *p, std::size_t n) {
    if (!f.read(reinterpret_cast<char *>(p), static_cast<std::streamsize>(n)))
        throw std::runtime_error("Incomplete or unreadable WAVE file");
}
} // namespace
namespace vox {
Wave::Wave(const std::filesystem::path &path) : in_(path, std::ios::binary) {
    if (!in_)
        throw std::runtime_error("Cannot open the input WAVE file");
    in_.seekg(0, std::ios::end);
    const auto physical = in_.tellg();
    in_.seekg(0);
    std::array<unsigned char, 16> h{};
    exact(in_, h.data(), 12);
    if (std::memcmp(h.data(), "RIFF", 4) || std::memcmp(h.data() + 8, "WAVE", 4))
        throw std::runtime_error("Expected RIFF WAVE; normalize input to mono PCM16 at 16000 Hz");
    const std::uint64_t end = std::uint64_t(u32(h.data() + 4)) + 8;
    if (physical < 0 || end > static_cast<std::uint64_t>(physical) || end < 12)
        throw std::runtime_error("Invalid RIFF length");
    bool fmt = false, data = false;
    std::uint64_t offset = 0;
    for (std::uint64_t pos = 12; pos + 8 <= end;) {
        in_.seekg(static_cast<std::streamoff>(pos));
        exact(in_, h.data(), 8);
        const auto size = u32(h.data() + 4);
        const auto next = pos + 8 + size + (size % 2);
        if (next > end)
            throw std::runtime_error("Invalid WAVE chunk length");
        if (!std::memcmp(h.data(), "fmt ", 4)) {
            if (fmt || size < 16)
                throw std::runtime_error("Invalid WAVE format chunk");
            exact(in_, h.data(), 16);
            if (u16(h.data()) != 1 || u16(h.data() + 2) != 1 || u32(h.data() + 4) != 16000 ||
                u32(h.data() + 8) != 32000 || u16(h.data() + 12) != 2 || u16(h.data() + 14) != 16)
                throw std::runtime_error("Worker input must be mono 16-bit PCM WAVE at 16000 Hz");
            fmt = true;
        } else if (!std::memcmp(h.data(), "data", 4)) {
            if (data || size % 2)
                throw std::runtime_error("Invalid WAVE sample data");
            data = true;
            offset = pos + 8;
            remaining_ = size / 2;
        }
        pos = next;
    }
    if (!fmt || !data || !remaining_)
        throw std::runtime_error("WAVE has no usable audio");
    in_.seekg(static_cast<std::streamoff>(offset));
}
std::vector<float> Wave::read(std::uint64_t count) {
    const auto n = static_cast<std::size_t>(std::min(count, remaining_));
    std::vector<float> pcm(n);
    std::array<unsigned char, 8192> buf{};
    for (std::size_t i = 0; i < n;) {
        const auto take = std::min(n - i, buf.size() / 2);
        exact(in_, buf.data(), take * 2);
        for (std::size_t j = 0; j < take; ++j) {
            int s = u16(buf.data() + j * 2);
            if (s >= 32768)
                s -= 65536;
            pcm[i + j] = static_cast<float>(s) / 32768.0f;
        }
        i += take;
    }
    remaining_ -= n;
    return pcm;
}
} // namespace vox
