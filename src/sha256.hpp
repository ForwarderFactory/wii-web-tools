#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <cstddef>

struct sha256_ctx {
    std::uint32_t state[8] = {
        0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
        0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19
    };
    std::uint64_t bit_len = 0;
    std::uint8_t buffer[64]{};
    std::size_t buffer_len = 0;
};

class streaming_hasher {
public:
    void update(const char* data, std::size_t len);
    std::string hex_digest();
private:
    sha256_ctx ctx_{};
};