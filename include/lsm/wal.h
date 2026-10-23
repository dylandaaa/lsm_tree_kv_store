#pragma once

#include <filesystem>
#include <cstdint>
#include <string>

#include "lsm/format.h"

class Wal {
  public:
    explicit Wal(const std::filesystem::path& path);   // Opens; Throws on failure
    ~Wal();                                            // Syncs + closes, swallows errors

    Wal(const Wal&)            = delete;               // One fd, one owner
    Wal& operator=(const Wal&) = delete;

    void append(RecordType type, uint64_t seq, const std::string& key, const std::string& value);          // Serialize + write + fsync
    void sync();                                                                                           // Explicit flush, may throw

  private:
    int fd_;
};
