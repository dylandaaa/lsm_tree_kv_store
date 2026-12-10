#include "lsm/db.h"

#include <gtest/gtest.h>
#include <unistd.h>

#include <filesystem>
#include <string>

// A DB is a directory, so every test needs its own scratch path. SetUp only
// NAMES the directory — it deliberately does not create it, because creating
// it is DB's job. TearDown removes it, so tests never see each other's files.
//
// Note the asymmetry: DB creating the directory does not mean DB removes it.
// The directory is persistent state, and a destructor that deleted your
// database would be a memorable bug.
class DBTest : public ::testing::Test {
  protected:
    void SetUp() override {
        dir_ = std::filesystem::temp_directory_path() /
               ("db_test_" + std::to_string(::getpid()) + "_" +
                ::testing::UnitTest::GetInstance()->current_test_info()->name());
    }

    void TearDown() override { std::filesystem::remove_all(dir_); }

    std::filesystem::path dir_;
};

// Unit tests for the engine module.
TEST_F(DBTest, ConstructingOverMissingDirectoryCreatesIt) {
    // Pins the initializer-list ordering: PrepareDir has to run before wal_ is
    // constructed, because open() with O_CREAT creates a file, never its parent
    // directory. Get the ordering wrong and this throws ENOENT from Wal.
    ASSERT_FALSE(std::filesystem::exists(dir_));

    DB test_db(dir_);

    EXPECT_TRUE(std::filesystem::is_directory(dir_));
    EXPECT_TRUE(std::filesystem::exists(dir_ / "wal.log"));
}
TEST_F(DBTest, OverwriteReturnsNewestValue) {
    // This test tests if the put operation overwrittes values given the same key but different value
    DB test_db(dir_);

    test_db.Put("test_key", "test_val_1");
    test_db.Put("test_key", "test_val_2");

    auto result = test_db.Get("test_key");
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result.value(), "test_val_2");
}

TEST_F(DBTest, GetOnDeletedKeyReturnsEmpty) {
    // This test tests if a deleted key returns empty
    DB test_db(dir_);

    test_db.Put("test_key", "test_val_1");
    test_db.Del("test_key");

    auto result = test_db.Get("test_key");
    EXPECT_FALSE(result.has_value());
}

TEST_F(DBTest, GetOnMissingKeyReturnsEmpty) {
    // This test tests if get on a non-existing key returns empty
    DB test_db(dir_);

    auto result = test_db.Get("test_key");

    EXPECT_FALSE(result.has_value());
}

TEST_F(DBTest, DeleteOnMissingKeyIsSafeAndReadsEmpty) {
    // This test tests if deleting a non-existing key and retrieving it returns empty
    DB test_db(dir_);

    test_db.Del("test_key");
    auto result = test_db.Get("test_key");

    EXPECT_FALSE(result.has_value());
}

TEST_F(DBTest, KeysIterateInSortedOrder) {
    // This test tests if the iterator returns a sorted vector
    DB test_db(dir_);
    std::vector<DB::KeyInfo> key_vector;
    std::vector<DB::KeyInfo> sorted_key_vector = {{"test_key_1", false},
                                                  {"test_key_2", true},
                                                  {"test_key_3", false},
                                                  {"test_key_4", false},
                                                  {"test_key_5", false}};

    test_db.Put("test_key_5", "test_value_5");
    test_db.Put("test_key_3", "test_value_3");
    test_db.Put("test_key_1", "test_value_1");
    test_db.Put("test_key_2", "test_value_2");
    test_db.Put("test_key_4", "test_value_4");

    test_db.Del("test_key_2");

    key_vector = test_db.Scan();

    EXPECT_EQ(key_vector, sorted_key_vector);
}

TEST_F(DBTest, KeysIterateAccordingToUnsignedCharOrder) {
    // This tests if the comparator compares based on lexicographical order,
    // and whether it follows the unsigned bytes structure. This test also
    // tests for prefix + length tiebreak
    DB test_db(dir_);
    std::vector<DB::KeyInfo> key_vector;
    std::vector<DB::KeyInfo> sorted_key_vector = {{"10", false},   {"100", false},    {"9", false},
                                                  {"user", false}, {"user:1", false}, {"é", false}};

    // "é" is UTF-8 C3 A9 — a 2-byte key whose first byte is >= 0x80.
    ASSERT_EQ(std::string("é").size(), 2u);

    test_db.Put("é", "val");
    test_db.Put("9", "val");
    test_db.Put("user:1", "val");
    test_db.Put("100", "val");
    test_db.Put("10", "val");
    test_db.Put("user", "val");

    key_vector = test_db.Scan();

    EXPECT_EQ(key_vector, sorted_key_vector);
}

TEST_F(DBTest, RestartRecoversAllWritesFromWal) {
    // Stand-in for a hard crash test (see DBCrashTest in db_crash_test.cpp
    // for the real fork()+SIGKILL version): no graceful "flush" step exists
    // yet at M2 — there's nothing to call before the first DB goes out of
    // scope — so simply letting it be destroyed and constructing a second
    // DB over the same WAL path is exactly what a restart after any kind
    // of unclean shutdown looks like from the WAL's point of view.
    {
        DB first(dir_);
        first.Put("a", "1");
        first.Put("b", "2");
        first.Put("c", "3");
        first.Del("b");
    }  // first and its Wal member are destroyed here

    DB second(dir_);
    EXPECT_EQ(second.Get("a").value(), "1");
    EXPECT_FALSE(second.Get("b").has_value());
    EXPECT_EQ(second.Get("c").value(), "3");

    const std::vector<DB::KeyInfo> expected = {
        {"a", false},
        {"b", true},
        {"c", false},
    };
    EXPECT_EQ(second.Scan(), expected);
}
