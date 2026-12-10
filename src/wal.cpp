// clang-format off
// Invariants:
// - All integers little-endian. Serialized field by field — never memcpy a struct.
// - Replay rejects a record when remaining_bytes_in_file < 21,
//   or when key_size + value_size > remaining_bytes_after_header.
//   Then verify CRC. Failure at any of these three = torn tail → discard and truncate.

// Structure: offset  0       4              12          16            20   21
//       +-------+--------------+-----------+--------------+----+---------+-----------+
//       | CRC32 | Sequence     | Key Size  | Value Size   |Type|   Key   |   Value   |
//       |  4B   |     8B       |    4B     |     4B       | 1B |  var    |   var     |
//       +-------+--------------+-----------+--------------+----+---------+-----------+
//       |<-4B-->|<------------------ header, 21B total ------------------>|
//               |<-------------------- CRC covers bytes 4..end ---------------------->|

// clang-format on
#include <fcntl.h>
#include <unistd.h>
#include <cerrno>
#include <cstddef>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <system_error>

#include "lsm/wal.h"

namespace {

// Serialize an unsigned integer as little-endian bytes, appending to buf.
// Least-significant byte first, so the byte order lives in this loop rather
// than in the CPU's memory layout — identical output on a big-endian host.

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

// Inverse of PutU32/PutU64: read a little-endian integer out of `buf`
// starting at `offset`. Built the same byte-at-a-time way, for the same
// reason — no reinterpret_cast of raw bytes onto an integer type, which
// would bake in the host's endianness and alignment assumptions instead
// of the file format's.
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

// CRC-32/ISO-HDLC — the "standard" CRC32 used by zlib, Ethernet, gzip, PNG,
// and (not coincidentally) LevelDB's own log format. Picking the common one
// means replay can be checked against reference implementations/tools if
// something ever looks wrong, and there's no ambiguity about which variant
// to reconstruct on the read side.
//
// Table-driven CRC32: built once, reused for every byte of every record.
// A function-local static initializes on first call and persists for the
// life of the program — cheaper than recomputing the table every append.
const uint32_t* Crc32Table() {
    static uint32_t table[256];
    static bool initialized = false;
    if (!initialized) {
        constexpr uint32_t kPoly = 0xEDB88320u;  // reversed CRC-32/ISO-HDLC polynomial
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int bit = 0; bit < 8; ++bit) {
                c = (c & 1) ? (kPoly ^ (c >> 1)) : (c >> 1);
            }
            table[i] = c;
        }
        initialized = true;
    }
    return table;
}

// Computes CRC-32/ISO-HDLC over [data, data+n). This matches the "crc32"
// most people already know (zlib's crc32(), Python's zlib.crc32()).
uint32_t Crc32(const char* data, std::size_t n) {
    const uint32_t* table = Crc32Table();
    uint32_t crc = 0xFFFFFFFFu;  // initial value, per the standard
    for (std::size_t i = 0; i < n; ++i) {
        const unsigned char byte = static_cast<unsigned char>(data[i]);
        crc = table[(crc ^ byte) & 0xFF] ^ (crc >> 8);
    }
    return crc ^ 0xFFFFFFFFu;  // final XOR, per the standard
}

// write() may write fewer bytes than requested (a "short write"), so loop
// until everything is out. Without this the log silently loses bytes.
void WriteAll(int fd, const char* data, std::size_t n) {
    while (n > 0) {
        const ssize_t written = write(fd, data, n);
        if (written < 0) {
            if (errno == EINTR) {
                continue;  // interrupted by a signal before writing anything; retry
            }
            const int err = errno;  // capture before anything else can clobber it
            throw std::system_error{err, std::generic_category(), "WAL write"};
        }
        data += written;
        n -= static_cast<std::size_t>(written);
    }
}

}  // namespace

Wal::Wal(const std::filesystem::path& path) : fd_(open(path.c_str(), O_WRONLY | O_APPEND | O_CREAT, 0600)){
    if (fd_ == -1) {
        throw std::system_error{errno, std::generic_category(), strerror(errno)};
    }
}

Wal::~Wal() {
    fsync(fd_);
    close(fd_);
}

void Wal::Append(RecordType type, uint64_t seq, const std::string& key, const std::string& value) {
    // Validate at the boundary so the static_casts below are provably safe.
    // constexpr evaluates this at compile time, reducing runtime overhead.
    constexpr std::size_t kMaxField = std::numeric_limits<uint32_t>::max();
    if (key.size() > kMaxField) {
        throw std::length_error{"WAL key exceeds uint32_t"};
    }
    if (value.size() > kMaxField) {
        throw std::length_error{"WAL value exceeds uint32_t"};
    }

    // Build the whole record in memory first, so it goes out in ONE write().
    std::string buf;
    buf.reserve(kHeaderSize + key.size() + value.size());

    PutU32(buf, 0);  // CRC placeholder — reserve the space, backfill below
    PutU64(buf, seq);
    PutU32(buf, static_cast<uint32_t>(key.size()));
    PutU32(buf, static_cast<uint32_t>(value.size()));
    buf.push_back(static_cast<char>(type));
    buf.append(key);
    buf.append(value);

    // CRC covers everything AFTER the 4-byte CRC field itself (bytes 4..end),
    // per the format diagram — sequence, sizes, type, key, value. Backfill
    // it into the placeholder now that the whole record is in memory.
    const uint32_t crc = Crc32(buf.data() + sizeof(uint32_t), buf.size() - sizeof(uint32_t));
    for (int i = 0; i < 4; ++i) {
        buf[i] = static_cast<char>((crc >> (8 * i)) & 0xFF);  // little-endian, same convention as PutU32
    }

    // WAL append must COMPLETE before the memtable is mutated — that is what
    // "write-ahead" means. DB relies on this call being durable on return.
    WriteAll(fd_, buf.data(), buf.size());
    Sync();
}

void Wal::Sync() {
    if (fsync(fd_) != 0) {
        const int err = errno;
        throw std::system_error{err, std::generic_category(), "WAL fsync"};
    }
}

std::vector<WalRecord> Wal::Replay(const std::filesystem::path& path) {
    // O_CREAT: a WAL nobody has ever written to is "no history", not an
    // error — happens on a brand-new DB's first startup. O_RDWR because
    // a torn tail must be ftruncate'd away below; never O_TRUNC (invariant 5)
    // — this call must never be the thing that erases a log.
    const int fd = open(path.c_str(), O_RDWR | O_CREAT, 0600);
    if (fd == -1) {
        const int err = errno;
        throw std::system_error{err, std::generic_category(), "opening WAL for replay"};
    }

    // Pull the whole file into memory up front, the same way Append() builds
    // a whole record before writing it. WAL files are small at this
    // milestone; streaming is a later optimization, not a correctness need.
    std::string bytes;
    char chunk[4096];
    for (;;) {
        const ssize_t n = read(fd, chunk, sizeof(chunk));
        if (n == 0) {
            break;  // EOF
        }
        if (n < 0) {
            if (errno == EINTR) {
                continue;  // interrupted before reading anything; retry
            }
            const int err = errno;
            close(fd);
            throw std::system_error{err, std::generic_category(), "WAL read"};
        }
        bytes.append(chunk, static_cast<std::size_t>(n));
    }

    std::vector<WalRecord> records;
    std::size_t pos = 0;  // offset of the record currently being examined

    while (true) {
        const std::size_t remaining = bytes.size() - pos;
        if (remaining == 0) {
            break;  // clean end of file: every record was whole
        }
        if (remaining < kHeaderSize) {
            break;  // not enough bytes left for even a header — torn tail
        }

        const uint32_t stored_crc  = GetU32(bytes, pos);
        const uint64_t seq         = GetU64(bytes, pos + 4);
        const uint32_t key_size    = GetU32(bytes, pos + 12);
        const uint32_t value_size  = GetU32(bytes, pos + 16);
        const uint8_t type_byte    = static_cast<uint8_t>(bytes[pos + 20]);

        // Widen to uint64_t before adding: key_size and value_size are each
        // untrusted bytes off disk, and two uint32_t near their max could
        // overflow a 32-bit sum. This comparison must not wrap around.
        const std::size_t body_remaining = remaining - kHeaderSize;
        if (static_cast<uint64_t>(key_size) + value_size > body_remaining) {
            break;  // key/value claims more bytes than the file actually has — torn tail
        }

        const std::size_t record_size = kHeaderSize + key_size + value_size;
        const uint32_t actual_crc =
            Crc32(bytes.data() + pos + 4, record_size - sizeof(uint32_t));
        if (actual_crc != stored_crc) {
            break;  // checksum mismatch: a torn write left inconsistent bytes
        }

        // Validate at the boundary (invariant 4) before trusting the byte
        // as a RecordType — an unrecognised tag is just more evidence this
        // is the torn tail rather than a real record.
        if (type_byte != static_cast<uint8_t>(RecordType::VALUE) &&
            type_byte != static_cast<uint8_t>(RecordType::TOMB)) {
            break;
        }

        WalRecord record;
        record.seq = seq;
        record.type = static_cast<RecordType>(type_byte);
        record.key = bytes.substr(pos + kHeaderSize, key_size);
        record.value = bytes.substr(pos + kHeaderSize + key_size, value_size);
        records.push_back(std::move(record));

        pos += record_size;
    }

    // pos is the end of the last fully valid record. Anything past it is a
    // torn tail and MUST be discarded (invariant 10): new appends land at
    // EOF, so leftover garbage there would make every future replay stop
    // at the same spot and silently lose every record after it, forever.
    if (pos != bytes.size()) {
        if (ftruncate(fd, static_cast<off_t>(pos)) != 0) {
            const int err = errno;
            close(fd);
            throw std::system_error{err, std::generic_category(), "WAL ftruncate"};
        }
    }

    close(fd);
    return records;
}
