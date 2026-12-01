#include <gtest/gtest.h>

#include <fcntl.h>
#include <unistd.h>

#include <filesystem>
#include <string>

#include "lsm/format.h"
#include "lsm/wal.h"

// A GTest "fixture": a class that bundles setup/teardown shared by several
// TEST_F cases. GTest constructs a fresh instance (running SetUp) before
// each test and destroys it (running TearDown) after — so tests can't leak
// state into one another via a stray file left on disk.
class WalTest : public ::testing::Test {
  protected:
    void SetUp() override {
        // One temp directory per test process run, named after the test
        // itself so parallel test binaries never collide on the same path.
        dir_ = std::filesystem::temp_directory_path() /
               ("wal_test_" + std::to_string(::getpid()));
        std::filesystem::create_directories(dir_);
        path_ = dir_ / "test.wal";
    }

    void TearDown() override {
        // Remove everything the test created, even if the test failed
        // partway through — otherwise a crashed test poisons the next run.
        std::filesystem::remove_all(dir_);
    }

    // Reads the whole file back as raw bytes, for tests that want to inspect
    // the on-disk format directly rather than go through Wal's own API.
    std::string ReadWholeFile() const {
        int fd = open(path_.c_str(), O_RDONLY);
        if (fd == -1) {
            return "";
        }
        std::string contents;
        char chunk[256];
        ssize_t n;
        while ((n = read(fd, chunk, sizeof(chunk))) > 0) {
            contents.append(chunk, static_cast<std::size_t>(n));
        }
        close(fd);
        return contents;
    }

    std::filesystem::path dir_;
    std::filesystem::path path_;
};

TEST_F(WalTest, ConstructAndDestructLeavesEmptyFileOnDisk) {
    {
        Wal wal(path_);
    }  // destructor runs here: syncs + closes

    ASSERT_TRUE(std::filesystem::exists(path_));
    EXPECT_EQ(std::filesystem::file_size(path_), 0u);
}

TEST_F(WalTest, AppendMultipleRecordsWritesExpectedByteCount) {
    {
        Wal wal(path_);
        wal.append(RecordType::VALUE, 1, "k1", "v1");
        wal.append(RecordType::VALUE, 2, "k2", "v2longer");
        wal.append(RecordType::TOMB, 3, "k3", "");
    }

    // header(21) + key + value, summed across all three records.
    const std::size_t expected = (kHeaderSize + 2 + 2) + (kHeaderSize + 2 + 8) +
                                  (kHeaderSize + 2 + 0);
    EXPECT_EQ(std::filesystem::file_size(path_), expected);
}

TEST_F(WalTest, AppendedRecordMatchesByteFormatOnDisk) {
    {
        Wal wal(path_);
        wal.append(RecordType::VALUE, 42, "key", "val");
    }

    const std::string bytes = ReadWholeFile();
    ASSERT_EQ(bytes.size(), kHeaderSize + 3 + 3);

    // Bytes 4..11 are the sequence number, little-endian.
    uint64_t seq = 0;
    for (int i = 0; i < 8; ++i) {
        seq |= static_cast<uint64_t>(static_cast<unsigned char>(bytes[4 + i])) << (8 * i);
    }
    EXPECT_EQ(seq, 42u);

    // Bytes 12..15 are key_size, bytes 16..19 are value_size.
    EXPECT_EQ(static_cast<unsigned char>(bytes[12]), 3);
    EXPECT_EQ(static_cast<unsigned char>(bytes[16]), 3);

    // Byte 20 is the type tag; bytes 21.. are "key" then "val".
    EXPECT_EQ(static_cast<unsigned char>(bytes[20]), static_cast<unsigned char>(RecordType::VALUE));
    EXPECT_EQ(bytes.substr(21, 3), "key");
    EXPECT_EQ(bytes.substr(24, 3), "val");
}

TEST_F(WalTest, Crc32MatchesZlibReferenceValue) {
    {
        Wal wal(path_);
        wal.append(RecordType::VALUE, /*seq=*/1, "k", "v");
    }

    const std::string bytes = ReadWholeFile();
    ASSERT_EQ(bytes.size(), kHeaderSize + 1 + 1);

    uint32_t crc = 0;
    for (int i = 0; i < 4; ++i) {
        crc |= static_cast<uint32_t>(static_cast<unsigned char>(bytes[i])) << (8 * i);
    }

    // Computed independently with Python's zlib.crc32() over the exact
    // bytes 4..end this record produces (seq=1, key_size=1, value_size=1,
    // type=VALUE, "k", "v"). A match here proves Wal's CRC32 is the same
    // standard CRC-32/ISO-HDLC variant zlib/gzip/PNG use, not a lookalike.
    EXPECT_EQ(crc, 0x557cfb26u);
}

TEST_F(WalTest, ReopeningExistingWalNeverTruncates) {
    {
        Wal wal(path_);
        wal.append(RecordType::VALUE, 1, "a", "1");
    }
    const auto size_after_first_open = std::filesystem::file_size(path_);
    ASSERT_GT(size_after_first_open, 0u);

    {
        // Opening the same path again must preserve existing bytes — this is
        // where O_TRUNC would silently wipe the log (invariant 5).
        Wal wal(path_);
        wal.append(RecordType::VALUE, 2, "b", "2");
    }

    const auto size_after_second_open = std::filesystem::file_size(path_);
    EXPECT_EQ(size_after_second_open, size_after_first_open * 2);
}

TEST_F(WalTest, ReplayOnMissingFileReturnsEmpty) {
    // Nothing has ever been written to path_ — this must look like "no
    // history", not an error (a brand-new DB's very first startup).
    const std::vector<WalRecord> records = Wal::Replay(path_);
    EXPECT_TRUE(records.empty());
}

TEST_F(WalTest, ReplayReturnsAllRecordsInOrder) {
    {
        Wal wal(path_);
        wal.append(RecordType::VALUE, 1, "a", "1");
        wal.append(RecordType::VALUE, 2, "b", "2");
        wal.append(RecordType::TOMB, 3, "a", "");
    }

    const std::vector<WalRecord> records = Wal::Replay(path_);
    ASSERT_EQ(records.size(), 3u);

    EXPECT_EQ(records[0].seq, 1u);
    EXPECT_EQ(records[0].type, RecordType::VALUE);
    EXPECT_EQ(records[0].key, "a");
    EXPECT_EQ(records[0].value, "1");

    EXPECT_EQ(records[1].seq, 2u);
    EXPECT_EQ(records[1].key, "b");
    EXPECT_EQ(records[1].value, "2");

    EXPECT_EQ(records[2].seq, 3u);
    EXPECT_EQ(records[2].type, RecordType::TOMB);
    EXPECT_EQ(records[2].key, "a");
    EXPECT_EQ(records[2].value, "");
}

TEST_F(WalTest, ReplayTruncatesTornTailAndKeepsGoodRecords) {
    {
        Wal wal(path_);
        wal.append(RecordType::VALUE, 1, "a", "1");
        wal.append(RecordType::VALUE, 2, "b", "2");
    }
    const auto good_size = std::filesystem::file_size(path_);

    // Simulate a crash mid-append: open directly (bypassing Wal, which
    // always writes whole records) and dangle a few extra bytes off the
    // end — a header that never got its key/value bytes written.
    {
        int fd = open(path_.c_str(), O_WRONLY | O_APPEND);
        ASSERT_NE(fd, -1);
        const char garbage[10] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
        ASSERT_EQ(write(fd, garbage, sizeof(garbage)), 10);
        close(fd);
    }
    ASSERT_EQ(std::filesystem::file_size(path_), good_size + 10);

    const std::vector<WalRecord> records = Wal::Replay(path_);

    // The two whole records survive; the torn 10 bytes do not.
    ASSERT_EQ(records.size(), 2u);
    EXPECT_EQ(records[0].key, "a");
    EXPECT_EQ(records[1].key, "b");

    // And the file itself has been physically shrunk back to the last good
    // record boundary — invariant 10's "truncation is mandatory".
    EXPECT_EQ(std::filesystem::file_size(path_), good_size);
}

TEST_F(WalTest, ReplayThenAppendContinuesRightAfterLastGoodRecord) {
    {
        Wal wal(path_);
        wal.append(RecordType::VALUE, 1, "a", "1");
    }
    const auto good_size = std::filesystem::file_size(path_);

    {
        int fd = open(path_.c_str(), O_WRONLY | O_APPEND);
        ASSERT_NE(fd, -1);
        const char garbage[5] = {9, 9, 9, 9, 9};
        ASSERT_EQ(write(fd, garbage, sizeof(garbage)), 5);
        close(fd);
    }

    // Replaying truncates the torn tail, then a fresh Wal can append right
    // after the last good record instead of landing behind garbage bytes.
    Wal::Replay(path_);
    ASSERT_EQ(std::filesystem::file_size(path_), good_size);

    {
        Wal wal(path_);
        wal.append(RecordType::VALUE, 2, "b", "2");
    }

    const std::vector<WalRecord> records = Wal::Replay(path_);
    ASSERT_EQ(records.size(), 2u);
    EXPECT_EQ(records[0].key, "a");
    EXPECT_EQ(records[1].key, "b");
}
