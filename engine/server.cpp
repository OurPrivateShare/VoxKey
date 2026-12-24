#include "server.h"
#include <algorithm>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <streambuf>
#include <string_view>
namespace {
class LimitedBuffer final : public std::streambuf {
  public:
    LimitedBuffer(std::streambuf *inner, std::uint64_t bytes) : source_(inner), remaining_(bytes) {}
    std::uint64_t remaining() const { return remaining_; }

  protected:
    int_type underflow() override {
        if (!remaining_)
            return traits_type::eof();
        auto c = source_->sgetc();
        if (traits_type::eq_int_type(c, traits_type::eof()))
            throw std::runtime_error("Incomplete PCM frame");
        return c;
    }
    int_type uflow() override {
        auto c = underflow();
        if (!traits_type::eq_int_type(c, traits_type::eof())) {
            source_->sbumpc();
            --remaining_;
        }
        return c;
    }
    std::streamsize xsgetn(char *out, std::streamsize n) override {
        if (n <= 0)
            return 0;
        const auto take = static_cast<std::streamsize>(std::min(static_cast<std::uint64_t>(n), remaining_));
        if (!take)
            return 0;
        auto got = source_->sgetn(out, take);
        remaining_ -= static_cast<std::uint64_t>(got);
        if (got != take)
            throw std::runtime_error("Incomplete PCM frame");
        return got;
    }

  private:
    std::streambuf *source_;
    std::uint64_t remaining_;
};
std::string pathFrom64(std::string_view s) {
    static constexpr std::string_view alpha =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    if (s.empty() || s.size() % 4 || s.size() > 65536)
        throw std::runtime_error("Invalid base64 path");
    std::string out;
    out.reserve(s.size() * 3 / 4);
    for (size_t i = 0; i < s.size(); i += 4) {
        int v[4]{};
        int pad = 0;
        for (int j = 0; j < 4; ++j) {
            char c = s[i + j];
            if (c == '=') {
                if (j < 2 || i + 4 != s.size())
                    throw std::runtime_error("Invalid path padding");
                ++pad;
                continue;
            }
            auto p = alpha.find(c);
            if (p == std::string_view::npos || pad)
                throw std::runtime_error("Invalid base64 path");
            v[j] = static_cast<int>(p);
        }
        int x = (v[0] << 18) | (v[1] << 12) | (v[2] << 6) | v[3];
        out += char(x >> 16);
        if (pad < 2)
            out += char(x >> 8);
        if (!pad)
            out += char(x);
    }
    if (out.find('\0') != out.npos)
        throw std::runtime_error("NUL not permitted in file path");
    return out;
}
bool digits(std::string_view s, size_t limit) {
    return !s.empty() && s.size() <= limit && s.find_first_not_of("0123456789") == s.npos;
}
} // namespace
namespace vox {
void serve(std::istream &in, const BatchJob &job) {
    for (;;) {
        std::string line;
        char c = 0;
        while (in.get(c) && c != '\n') {
            if (line.size() >= 65600)
                throw std::runtime_error("Worker command exceeds limit");
            line += c;
        }
        if (!in && line.empty())
            return;
        if (!in)
            throw std::runtime_error("Incomplete worker header");
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (line == "QUIT")
            return;
        const auto p = line.find(' '), q = p == line.npos ? line.npos : line.find(' ', p + 1);
        if (p == line.npos || q == line.npos)
            throw std::runtime_error("Expected FILE or PCM frame");
        const auto type = line.substr(0, p), id = line.substr(p + 1, q - p - 1), value = line.substr(q + 1);
        if (!digits(id, 20))
            throw std::runtime_error("Worker job ID must be 1-20 decimal digits");
        if (type == "FILE")
            job(id, pathFrom64(value), false, in);
        else if (type == "PCM") {
            if (!digits(value, 10))
                throw std::runtime_error("Invalid PCM byte length");
            auto n = std::stoull(value);
            if (!n || n % 2 || n > UINT64_C(4294967294))
                throw std::runtime_error("PCM frame length must be an even number up to 4 GiB-2");
            LimitedBuffer limited(in.rdbuf(), n);
            std::istream raw(&limited);
            job(id, {}, true, raw);
            if (limited.remaining())
                throw std::runtime_error("PCM body was not completely consumed");
        } else
            throw std::runtime_error("Unknown worker command");
    }
}
} // namespace vox
