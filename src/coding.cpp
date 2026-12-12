#include "lsm/coding.h"

namespace {

// Table-driven CRC32: built once, then reused for every byte of every record.
// A function-local static initializes on first call and persists for the life
// of the program — cheaper than rebuilding the table on every Append.
//
// Deliberately NOT declared in coding.h. Callers have no business reaching the
// table, and keeping it in this anonymous namespace gives it internal linkage,
// so it cannot collide with any other Crc32Table linked into the program.
const uint32_t* Crc32Table() {
    static uint32_t table[256];
    static bool initialized = false;
    if (!initialized) {
        constexpr uint32_t kPoly = 0xEDB88320U;  // reversed CRC-32/ISO-HDLC polynomial
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int bit = 0; bit < 8; ++bit) {
                c = ((c & 1) != 0U) ? (kPoly ^ (c >> 1)) : (c >> 1);
            }
            table[i] = c;
        }
        initialized = true;
    }
    return table;
}

}  // namespace

void PutU32(std::string& buf, uint32_t v) {
    for (int i = 0; i < 4; ++i) {
        buf.push_back(static_cast<char>(v & 0xFF));  // take the low byte
        v >>= 8;                                     // promote the next one
    }
}

void PutU64(std::string& buf, uint64_t v) {
    for (int i = 0; i < 8; ++i) {
        buf.push_back(static_cast<char>(v & 0xFF));
        v >>= 8;
    }
}

uint32_t GetU32(const std::string& buf, std::size_t offset) {
    uint32_t v = 0;
    for (int i = 3; i >= 0; --i) {
        v = (v << 8) | static_cast<unsigned char>(buf[offset + static_cast<std::size_t>(i)]);
    }
    return v;
}

uint64_t GetU64(const std::string& buf, std::size_t offset) {
    uint64_t v = 0;
    for (int i = 7; i >= 0; --i) {
        v = (v << 8) | static_cast<unsigned char>(buf[offset + static_cast<std::size_t>(i)]);
    }
    return v;
}

uint32_t Crc32(const char* data, std::size_t n) {
    const uint32_t* table = Crc32Table();
    uint32_t crc = 0xFFFFFFFFU;  // initial value, per the standard
    for (std::size_t i = 0; i < n; ++i) {
        const unsigned char byte = static_cast<unsigned char>(data[i]);
        crc = table[(crc ^ byte) & 0xFF] ^ (crc >> 8);
    }
    return crc ^ 0xFFFFFFFFU;  // final XOR, per the standard
}
