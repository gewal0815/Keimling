#pragma once
#include <array>
#include <cctype>
#include <cstdint>
#include <random>
#include <string>

namespace keimling {

// Random RFC 4122 version-4 UUID, lowercase "xxxxxxxx-xxxx-4xxx-yxxx-xxxxxxxxxxxx".

// True for the canonical 36-char form (any version). Used to reject unsafe file names.



inline std::string generateUuid() {
    static thread_local std::mt19937_64 rng{[] {
        std::random_device rd;
        std::seed_seq seq{rd(), rd(), rd(), rd(), rd(), rd(), rd(), rd()};
        return std::mt19937_64(seq);
    }()};
    std::array<uint8_t, 16> b{};
    for (size_t k = 0; k < 16; k += 8) {
        uint64_t r = rng();
        for (size_t j = 0; j < 8; ++j) b[k + j] = uint8_t(r >> (j * 8));
    }
    b[6] = uint8_t((b[6] & 0x0F) | 0x40); // version 4
    b[8] = uint8_t((b[8] & 0x3F) | 0x80); // variant 10xx
    static const char* hex = "0123456789abcdef";
    std::string out;
    out.reserve(36);
    for (size_t k = 0; k < 16; ++k) {
        if (k == 4 || k == 6 || k == 8 || k == 10) out += '-';
        out += hex[b[k] >> 4];
        out += hex[b[k] & 0x0F];
    }
    return out;
}

inline bool isValidUuid(const std::string& s) {
    if (s.size() != 36) return false;
    for (size_t k = 0; k < 36; ++k) {
        if (k == 8 || k == 13 || k == 18 || k == 23) { if (s[k] != '-') return false; }
        else if (!std::isxdigit(static_cast<unsigned char>(s[k]))) return false;
    }
    return true;
}

} // namespace keimling
