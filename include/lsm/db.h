#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <optional>
#include <ostream>
#include <map>
#include <vector>

#include "lsm/format.h"
#include "lsm/wal.h"

class DB {
  public:
    // Opens (or creates) the WAL at wal_path and replays any records
    // already sitting in it into the memtable before returning — so a DB
    // constructed over a WAL from a previous run picks up exactly where
    // that run left off, instead of starting from an empty, wrong view.
    explicit DB(const std::filesystem::path& wal_path);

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

    std::optional<std::string> get(const std::string& k) const;
    void put(const std::string& k, std::string v_str);
    void del(const std::string& k);
    std::vector<KeyInfo> scan() const;

  private:
    struct Record {
        uint64_t seq;
        RecordType type;
        std::string value;
    };

    Wal wal_;                  // durability log — every put/del hits this before db_
    uint64_t next_seq_;        // DB owns sequence numbers (see architecture note in CLAUDE.md)
    std::map<std::string, Record> db_;
};
