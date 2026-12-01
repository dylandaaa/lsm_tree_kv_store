#pragma once

#include <filesystem>
#include <cstdint>
#include <string>
#include <vector>

#include "lsm/format.h"

// One fully-parsed, checksum-verified WAL record, as handed back by
// Wal::Replay. Mirrors the on-disk fields in format.h minus the CRC —
// a record that made it into this vector has already proven its CRC matches,
// so callers never need to re-check it.
struct WalRecord {
    uint64_t seq;
    RecordType type;
    std::string key;
    std::string value;
};

class Wal {
  public:
    explicit Wal(const std::filesystem::path& path);   // Opens; Throws on failure
    ~Wal();                                            // Syncs + closes, swallows errors

    Wal(const Wal&)            = delete;               // One fd, one owner
    Wal& operator=(const Wal&) = delete;

    void append(RecordType type, uint64_t seq, const std::string& key, const std::string& value);          // Serialize + write + fsync
    void sync();                                                                                           // Explicit flush, may throw

    // Reads every complete, checksum-valid record from `path`, in the order
    // they were written. If the file doesn't exist yet, that's just "no
    // history" — returns an empty vector, not an error.
    //
    // A torn tail (the file ends mid-record — a crash interrupted the last
    // append) is NOT an error either: it's the expected shape of an
    // unclean shutdown. Replay truncates the file down to the last fully
    // valid record with ftruncate and simply stops, so the caller gets back
    // only writes that were actually durable, and the next append lands
    // right after them instead of behind garbage.
    static std::vector<WalRecord> Replay(const std::filesystem::path& path);

  private:
    int fd_;
};
