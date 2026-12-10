#include "lsm/db.h"

#include <cstdint>

#include "lsm/format.h"

// wal_(wal_path) opens (or creates) the log file immediately — this can
// throw (bad path, permissions), which is fine: a DB that can't durably
// log should not come into existence at all.
// const on parameters indicate this value is not going to be changed in the function.
// combined with passing the reference, the large object is not copied, rather refers to the same object/variable.
DB::DB(const std::filesystem::path& wal_path) : wal_(wal_path), next_seq_(1) {
    // Replay walks the WAL in the order records were written, so applying
    // each one to db_ in that same order reconstructs the exact state the
    // memtable had right before whatever ended the previous run.
    for (const WalRecord& record : Wal::Replay(wal_path)) {
        Record r{record.seq, record.type, record.value};
        db_[record.key] = r;

        // Keep new sequence numbers strictly after anything already on
        // disk, so a restart never reuses one that's already been logged.
        if (record.seq >= next_seq_) {
            next_seq_ = record.seq + 1;
        }
    }
}

std::optional<std::string> DB::Get(const std::string& k) const {
    auto it = db_.find(k);
    if (it == db_.end()) {
        return std::nullopt;
    }
    const Record& r = it->second;
    if (r.type == RecordType::TOMB) {
        return std::nullopt;
    }
    return r.value;
}

void DB::Put(const std::string& k, std::string v_str) {
    // WAL append must COMPLETE before the memtable is mutated (invariant 1):
    // if this throws, db_ below is never touched, so a failed/incomplete
    // log write can never become a write that's "visible but not durable".
    const uint64_t seq = next_seq_++;
    wal_.Append(RecordType::VALUE, seq, k, v_str);

    Record r{seq, RecordType::VALUE, v_str};
    db_[k] = r;
}

void DB::Del(const std::string& k) {
    // A delete is a write (invariant 2): log the tombstone unconditionally,
    // same as put — no find(), no "key wasn't there so skip it".
    const uint64_t seq = next_seq_++;
    wal_.Append(RecordType::TOMB, seq, k, "");

    Record r{seq, RecordType::TOMB, ""};
    db_[k] = r;
}

std::vector<DB::KeyInfo> DB::Scan() const {
    std::vector<KeyInfo> key_vector;
    key_vector.reserve(db_.size());
    for (auto it = db_.begin(); it != db_.end(); ++it) {
        const auto& key = it->first;
        const auto& record = it->second;

        key_vector.push_back({key, record.type == RecordType::TOMB});
    }

    return key_vector;
}
