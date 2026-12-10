#include <cstdint>
#include <iostream>
#include <string>

#include "lsm/db.h"

// Takes the DB DIRECTORY, not a WAL path — DB creates the directory itself.
//
// Standalone helper process for the WAL crash-recovery test (see
// tests/db_crash_test.cpp). It writes sequentially numbered keys forever
// and is deliberately never given a graceful shutdown path: the whole
// point of the test is that the parent sends this process a real SIGKILL
// mid-run, exactly like a real crash, with no chance for this code to
// react to it or clean up first.
int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "usage: crash_writer <db_dir>\n";
        return 1;
    }

    DB db(argv[1]);
    for (uint64_t i = 0;; ++i) {
        db.Put("key_" + std::to_string(i), "val_" + std::to_string(i));
    }
}
