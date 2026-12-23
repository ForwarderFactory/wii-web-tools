#include <cstdint>
#include <cstring>
#include <memory>
#include <algorithm>

#include "sha256.hpp"

namespace sha256_impl {
    static std::uint32_t rotr(std::uint32_t x, std::uint32_t n) { return (x >> n) | (x << (32 - n)); }

    static void transform(sha256_ctx& ctx, const std::uint8_t* data) {
        static constexpr std::uint32_t k[64] = {
            0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
            0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
            0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
            0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
            0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
            0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
            0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
            0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2
        };

        std::uint32_t w[64];
        for (int i = 0; i < 16; ++i) {
            w[i] = (static_cast<std::uint32_t>(data[i * 4]) << 24) |
                   (static_cast<std::uint32_t>(data[i * 4 + 1]) << 16) |
                   (static_cast<std::uint32_t>(data[i * 4 + 2]) << 8) |
                   (static_cast<std::uint32_t>(data[i * 4 + 3]));
        }
        for (int i = 16; i < 64; ++i) {
            std::uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            std::uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }

        std::uint32_t a = ctx.state[0], b = ctx.state[1], c = ctx.state[2], d = ctx.state[3];
        std::uint32_t e = ctx.state[4], f = ctx.state[5], g = ctx.state[6], h = ctx.state[7];

        for (int i = 0; i < 64; ++i) {
            std::uint32_t s1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            std::uint32_t ch = (e & f) ^ (~e & g);
            std::uint32_t temp1 = h + s1 + ch + k[i] + w[i];
            std::uint32_t s0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            std::uint32_t temp2 = s0 + maj;

            h = g; g = f; f = e; e = d + temp1;
            d = c; c = b; b = a; a = temp1 + temp2;
        }

        ctx.state[0] += a; ctx.state[1] += b; ctx.state[2] += c; ctx.state[3] += d;
        ctx.state[4] += e; ctx.state[5] += f; ctx.state[6] += g; ctx.state[7] += h;
    }

    static void update(sha256_ctx& ctx, const std::uint8_t* data, std::size_t len) {
        ctx.bit_len += static_cast<std::uint64_t>(len) * 8;

        while (len > 0) {
            std::size_t to_copy = std::min(len, sizeof(ctx.buffer) - ctx.buffer_len);
            std::memcpy(ctx.buffer + ctx.buffer_len, data, to_copy);
            ctx.buffer_len += to_copy;
            data += to_copy;
            len -= to_copy;

            if (ctx.buffer_len == sizeof(ctx.buffer)) {
                transform(ctx, ctx.buffer);
                ctx.buffer_len = 0;
            }
        }
    }

    static std::string finalize(sha256_ctx& ctx) {
        std::uint64_t bit_len = ctx.bit_len;

        std::uint8_t pad = 0x80;

        update(ctx, &pad, 1);

        std::uint8_t zero = 0x00;

        while (ctx.buffer_len != 56) {
            update(ctx, &zero, 1);
        }

        std::uint8_t len_bytes[8];

        for (int i = 0; i < 8; ++i) {
            len_bytes[i] = static_cast<std::uint8_t>(bit_len >> (56 - i * 8));
        }

        std::memcpy(ctx.buffer + ctx.buffer_len, len_bytes, 8);
        transform(ctx, ctx.buffer);

        static constexpr char hex_chars[] = "0123456789abcdef";
        std::string result;
        result.reserve(64);

        for (std::uint32_t s : ctx.state) {
            for (int shift = 24; shift >= 0; shift -= 8) {
                auto byte = static_cast<std::uint8_t>(s >> shift);

                result += hex_chars[byte >> 4];
                result += hex_chars[byte & 0x0F];
            }
        }

        return result;
    }
}

void streaming_hasher::update(const char* data, std::size_t len) {
    sha256_impl::update(ctx_, reinterpret_cast<const std::uint8_t*>(data), len);
}

std::string streaming_hasher::hex_digest() {
    auto finalized = ctx_;
    return sha256_impl::finalize(finalized);
}