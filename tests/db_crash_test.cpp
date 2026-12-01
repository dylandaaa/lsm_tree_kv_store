#include <gtest/gtest.h>

#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

#include "lsm/db.h"

// CRASH_WRITER_PATH is injected by CMakeLists.txt as the absolute path to
// the crash_writer binary built from apps/crash_writer.cpp — see the
// target_compile_definitions call for lsm_tests.
#ifndef CRASH_WRITER_PATH
#error "CRASH_WRITER_PATH must be defined by CMake"
#endif

class DBCrashTest : public ::testing::Test {
  protected:
    void SetUp() override {
        dir_ = std::filesystem::temp_directory_path() /
               ("db_crash_test_" + std::to_string(::getpid()));
        std::filesystem::create_directories(dir_);
        wal_path_ = dir_ / "test.wal";
    }

    void TearDown() override {
        std::filesystem::remove_all(dir_);
    }

    std::filesystem::path dir_;
    std::filesystem::path wal_path_;
};

// This is the literal M2 "done when" criterion from CLAUDE.md: write keys,
// kill -9 mid-run, restart, and every acknowledged key is still there.
//
// "Acknowledged" here means "fsync'd by Wal::append before the process
// died" — crash_writer never gets a chance to do anything graceful, so
// whatever survives is exactly what the WAL's durability guarantee
// actually buys us, not what our own cleanup code happens to do.
TEST_F(DBCrashTest, KillMinusNineMidRunRecoversExactlyAcknowledgedPrefix) {
    const pid_t child = fork();
    ASSERT_NE(child, -1) << "fork failed";

    if (child == 0) {
        // Child process: exec() replaces this process's own code with
        // crash_writer's. If execl ever returns, it failed — bail out
        // with a distinct exit code rather than falling through into
        // GTest code that doesn't belong in this process.
        execl(CRASH_WRITER_PATH, CRASH_WRITER_PATH, wal_path_.c_str(), static_cast<char*>(nullptr));
        _exit(127);
    }

    // Parent: crash_writer loops forever, so ANY sleep here lands "mid
    // run" by construction — there is no finish line for it to cross.
    std::this_thread::sleep_for(std::chrono::milliseconds(20));

    ASSERT_EQ(kill(child, SIGKILL), 0) << "failed to signal child";

    int status = 0;
    ASSERT_EQ(waitpid(child, &status, 0), child);
    ASSERT_TRUE(WIFSIGNALED(status)) << "child did not die by signal";
    ASSERT_EQ(WTERMSIG(status), SIGKILL) << "child died by the wrong signal";

    // Restart: a fresh DB over the same WAL path replays whatever the
    // killed process managed to get fsync'd before it died.
    DB recovered(wal_path_);
    const std::vector<DB::KeyInfo> keys = recovered.scan();

    // scan() returns std::map's lexicographic string order, NOT numeric
    // insertion order ("key_10" sorts before "key_2") — so recover the
    // intended index from each key's suffix instead of assuming position
    // i holds key_i.
    std::vector<uint64_t> recovered_indices;
    recovered_indices.reserve(keys.size());
    for (const auto& info : keys) {
        EXPECT_FALSE(info.is_deleted) << "crash_writer never deletes anything";
        ASSERT_EQ(info.key.rfind("key_", 0), 0u) << "unrecognised key: " << info.key;

        const uint64_t idx = std::stoull(info.key.substr(4));
        recovered_indices.push_back(idx);

        const auto value = recovered.get(info.key);
        ASSERT_TRUE(value.has_value());
        EXPECT_EQ(value.value(), "val_" + std::to_string(idx));
    }

    // Single-writer, append-only WAL means recovery can only ever be a
    // contiguous prefix {0, 1, ..., k-1} — no gaps, no duplicates. A gap
    // would mean an acknowledged write silently vanished.
    std::sort(recovered_indices.begin(), recovered_indices.end());
    for (std::size_t i = 0; i < recovered_indices.size(); ++i) {
        EXPECT_EQ(recovered_indices[i], i) << "gap or duplicate at position " << i;
    }

    // Not a correctness assertion — just visible proof the test actually
    // exercised something, for the same reason CLAUDE.md asks for "here's
    // the proof" rather than a silent green checkmark.
    std::cerr << "[crash test] recovered " << keys.size()
              << " keys after a real SIGKILL mid-run\n";
}
