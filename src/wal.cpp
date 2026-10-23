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

#include <fcntl.h>
#include <unistd.h>
#include <cerrno>
#include <system_error>
#include <cstring>

#include "lsm/wal.h"

namespace {

// Serialize an unsigned integer as little-endian bytes, appending to buf.
// Least-significant byte first, so the byte order lives in this loop rather
// than in the CPU's memory layout — identical output on a big-endian host.

void put_u32(std::string& buf, uint32_t v) {
    for (int i = 0; i < 4; ++i) {
        buf.push_back(static_cast<char>(v & 0xFF));  // take the low byte
        v >>= 8;                                     // promote the next one
    }
}

void put_u64(std::string& buf, uint64_t v) {
    for (int i = 0; i < 8; ++i) {
        buf.push_back(static_cast<char>(v & 0xFF));
        v >>= 8;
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

void Wal::append(RecordType type, uint64_t seq, const std::string& key, const std::string& value) {

}

void Wal::sync() {

}
