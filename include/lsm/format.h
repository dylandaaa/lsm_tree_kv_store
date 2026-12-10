#pragma once

#include <cstddef>
#include <cstdint>

enum class RecordType : uint8_t { VALUE = 0, TOMB = 1 };

// Size of a WAL record's fixed header. Derived from the field widths rather
// than hardcoded, so it cannot drift if a field ever changes width.
//
//  CRC32 | Sequence | Key Size | Value Size | Type
//   4B   |    8B    |    4B    |     4B     |  1B    = 21B
constexpr std::size_t kHeaderSize = sizeof(uint32_t)    // CRC32
                                    + sizeof(uint64_t)  // sequence number
                                    + sizeof(uint32_t)  // key size
                                    + sizeof(uint32_t)  // value size
                                    + sizeof(uint8_t);  // record type
