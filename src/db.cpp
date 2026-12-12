#include "lsm/db.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <utility>

#include "lsm/format.h"

namespace {

// The WAL's name inside the DB directory. One definition, so the constructor
// and PrepareDir cannot disagree about where the log lives. Step 3 may promote
// this to format.h alongside the .sst naming rule.
constexpr const char* kWalFilename = "wal.log";

}  // namespace

// create_directories is mkdir -p, and returns false WITHOUT throwing when the
// directory already exists — exactly the reopen case. It does throw if the
// path exists as a regular file, which is the right outcome.
//
// Creation is unconditional, deliberately. LevelDB gates the same behaviour
// behind options.create_if_missing, which DEFAULTS TO FALSE, precisely so that
// a mistyped path fails loudly instead of handing back a silently empty
// database — "my data vanished" and "I opened the wrong directory" otherwise
// look identical. Revisit at M7 when there is a user-facing open path; for now
// every test needs creation and there is no user to mislead.
std::filesystem::path DB::PrepareDir(const std::filesystem::path& dir) {
    std::filesystem::create_directories(dir);
    return dir / kWalFilename;
}

// PrepareDir is called from the MEMBER INITIALIZER LIST, and that placement is
// the whole point. The initializer list runs BEFORE the constructor body, and
// wal_'s constructor calls open() with O_CREAT — which creates a FILE, never
// the directory holding it. Creating the directory in the body would be too
// late: Wal would already have failed with ENOENT.
//
// It takes the PARAMETER `dir`, not the member dir_, so it cannot depend on
// member initialization order.
//
// wal_ opening here can still throw (permissions, a path that is a file) — and
// that is correct: a DB that cannot durably log should not come into existence.
DB::DB(const std::filesystem::path& dir, std::size_t flush_threshold_bytes)
    : dir_(dir),
      wal_(PrepareDir(dir)),
      next_seq_(1),
      flush_threshold_bytes_(flush_threshold_bytes) {
    // Replay walks the WAL in the order records were written, so applying
    // each one to db_ in that same order reconstructs the exact state the
    // memtable had right before whatever ended the previous run.
    for (const WalRecord& record : Wal::Replay(dir_ / kWalFilename)) {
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

    Record r{seq, RecordType::VALUE, std::move(v_str)};
    db_[k] = std::move(r);
}

void DB::Del(const std::string& k) {
    // A delete is a write (invariant 2): log the tombstone unconditionally,
    // same as put — no find(), no "key wasn't there so skip it".
    const uint64_t seq = next_seq_++;
    wal_.Append(RecordType::TOMB, seq, k, "");

    Record r{seq, RecordType::TOMB, ""};
    db_[k] = std::move(r);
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
