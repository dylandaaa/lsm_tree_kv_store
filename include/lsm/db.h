#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <ostream>
#include <string>
#include <vector>

#include "lsm/format.h"
#include "lsm/wal.h"

class DB {
  public:
    // Flush the memtable once its encoded size passes this. Bytes, not entry
    // count: the point is bounding MEMORY, and entry count does not bound it
    // when entries range from 20 bytes to 20 KB. 4 MiB is LevelDB's
    // write_buffer_size default. A threshold you cannot make tiny is a
    // threshold you cannot test, hence the constructor parameter.
    static constexpr std::size_t kDefaultFlushThresholdBytes = std::size_t{4} * 1024 * 1024;

    // A DB is a DIRECTORY, not a file. It holds one WAL and, from M3, N .sst
    // files — so `dir` is the whole database, and DB creates it if absent
    // rather than making every caller know the layout.
    //
    // Replays the WAL inside it before returning, so a DB opened over a
    // directory from a previous run picks up exactly where that run left off
    // instead of starting from an empty, wrong view.
    explicit DB(const std::filesystem::path& dir,
                std::size_t flush_threshold_bytes = kDefaultFlushThresholdBytes);

    struct KeyInfo {
        std::string key;
        bool is_deleted;

        friend bool operator==(const KeyInfo& a, const KeyInfo& b) {
            return (a.key == b.key) && (a.is_deleted == b.is_deleted);
        }

        friend std::ostream& operator<<(std::ostream& os, const KeyInfo& ki) {
            return os << "{" << ki.key << "," << (ki.is_deleted ? "DELETED" : "live") << "}";
        }
    };

    std::optional<std::string> Get(const std::string& k) const;
    void Put(const std::string& k, std::string v_str);
    void Del(const std::string& k);
    std::vector<KeyInfo> Scan() const;

  private:
    struct Record {
        uint64_t seq;
        RecordType type;
        std::string value;
    };

    // Creates `dir` if absent and returns the path of the WAL inside it.
    // Static because it runs from the member initializer list, before any
    // member of this object exists — see the comment on the definition.
    static std::filesystem::path PrepareDir(const std::filesystem::path& dir);

    // DECLARATION ORDER IS LOAD-BEARING. Members are initialized in the order
    // declared here, not the order written in the initializer list, and wal_
    // can only be constructed once the directory exists.
    std::filesystem::path dir_;  // the database; owns the WAL and every .sst
    Wal wal_;                    // durability log — every Put/Del hits this before db_
    uint64_t next_seq_;          // DB owns sequence numbers (see CLAUDE.md)
    // [[maybe_unused]] because nothing reads this until step 7 wires up flush().
    // Clang's -Wunused-private-field would otherwise fail the -Werror CI build;
    // GCC has no equivalent warning, which is exactly why both are in the matrix.
    [[maybe_unused]] std::size_t flush_threshold_bytes_;
    std::map<std::string, Record> db_;
};
