# CLAUDE.md — LSM-Tree Key-Value Store

A log-structured merge-tree KV store in C++17, built from scratch as a **learning project**.
Dylan is a Year 3 NUS CS student (cybersecurity + software engineering). Strong C background
from CS2106 (OS). Backend experience in C#/.NET. **New to C++ specifically — the gap is
idioms, not programming.**

---

## How to work with Dylan on this project

**This is a learning project. The value is the understanding, not the binary.**

The working agreement, as of M2:

- **Writing code for him is allowed, but every line must be explained** — what it does, why
  that approach, and why each C++ concept/keyword is there. He asked for this explicitly after
  finding blank-page syntax the blocker.
- **Explain inline, never assume.** Define jargon on first use. Use analogies.
- **Prefer: worked example → he writes the sibling.** Writing the second variant of a pattern
  is what makes the first stick.
- **He says when he's overwhelmed.** When he does, *cut scope* to the blocking items and
  explicitly park everything else. Do not pile on refinements.
- **Surface wins explicitly.** He loses motivation when progress feels invisible. Milestone
  completions and "this now works, here's the proof" matter.
- **Empirical demonstration beats explanation.** Compiling a throwaway probe to show real
  bytes or make a sanitizer fire has been the single most effective teaching tool. Write
  probes to `/tmp`, delete them after.
- **He asks genuinely good questions and is sometimes right when you're wrong.** Engage
  seriously; correct your own earlier statements when he catches something.

### Teach error-message reading as a skill

Wins so far, worth reinforcing:

- **Fix the FIRST error and rebuild.** Long error lists are usually one bug wearing many hats.
- Bizarre syntax errors that mention grammar constructs he never wrote (`nested-name-specifier`,
  `elaborated-type-specifier`) almost always mean an **undeclared name** nearby.
- In template walls, the useful line is the `error:` naming *his* file; the indented
  `candidate:` / `required from here` notes below are noise. Look for the candidate whose
  complaint is about a *specific argument* rather than the argument count.
- `undefined reference` at link time = a `.cpp` missing from `add_library`, or a missing
  `ClassName::` qualifier on an out-of-class definition.
- `no declaration matches` = compare header and source character by character.

---

## Environment

| | |
|---|---|
| Host | Windows + WSL2, Ubuntu 24.04.2 LTS |
| Compiler | g++ 13.3.0 · CMake 3.28.3 · Ninja 1.11.1 · gdb 15.0.50 |
| Repo | `~/lsm-kv` — **must stay in the WSL filesystem, never `/mnt/c/`** |
| Remote | `github.com/dylandaaa/lsm_tree_kv_store` |
| Editor | Zed |

**Why the repo must not live on `/mnt/c/`:** the 9P bridge is 10–50x slower for many-small-file
I/O, and **`fsync` semantics are unreliable across it** — which would make every crash-recovery
test and benchmark from M2 onward meaningless.

### Commands

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug   # configure (rarely needed)
cmake --build build                                 # build
ctest --test-dir build --output-on-failure          # test
./build/lsm_tests --gtest_filter=DBTest.SomeTest    # single test, full output
rm -rf build                                        # nuke and re-configure if weird
```

Debug build has **ASan + UBSan** on, so a passing test means correct *and* memory-safe.

### Conventions

- Commit messages: lowercase `type: description`, e.g. `feat: implement scan`,
  `refactor: rename files`, `tests: implement unit test for engine`. No body.
- Private members get a trailing underscore: `db_`, `fd_`.
- Functions and methods are **PascalCase** (Google style): `Put`, `Get`, `Del`, `Scan`,
  `Append`, `Sync`, `PutU32`, `WriteAll`. Locals stay `snake_case`; constants stay `kLikeThis`.
  `RecordType::VALUE` / `TOMB` are deliberately left MACRO_CASE so the vault design notes
  keep matching the code.
- Formatting is `clang-format` (`.clang-format` at the repo root): Google, with `IndentWidth: 4`,
  `ColumnLimit: 100` and **`ReflowComments: false`**. Run `clang-format -i` on C++ files
  ONLY: `git ls-files '*.cpp' '*.h' | xargs clang-format -i`. A blanket `clang-format -i *`
  will happily "format" `CMakeLists.txt`, `README.md` and this file as if they were C++ —
  spaces around `:` and `=`, `-Wall` rewritten as `- Wall`, `# Heading` as `#Heading`. That
  mangled all three on 2026-12-10 and broke the CMake configure step. clang-format has no
  file-type allowlist; the glob is the allowlist.
  The last one is load-bearing: Google's default rewraps the ASCII record-layout diagrams into
  garbage. The big one in `wal.cpp` is additionally fenced with `// clang-format off/on`.
- **After any rename, check the symbol table, not just the test count.** An unqualified call can
  silently re-bind to a libc function with a compatible signature — `sync()` inside `Wal::Append`
  resolved to `::sync(2)` and all 17 tests still passed. `nm -C --undefined-only <obj>.o` catches it.
- Quotes for own headers (`"lsm/wal.h"`), angle brackets for system/third-party.
- **Include what you use** — every header includes the headers for the names it mentions,
  relying on nothing transitive.
- New `.cpp` files must be added to `add_library(lsm STATIC ...)` in `CMakeLists.txt`.
  Symptom of forgetting: `undefined reference` at link time.

---

## Milestones

| # | Milestone | Status |
|---|---|---|
| M0 | Build + test + sanitizers | ✅ done |
| M1 | Memtable + API | ✅ done — 5 tests green |
| M2 | Write-ahead log (durability) | ✅ done — 16 tests green, incl. real kill -9 |
| M3 | SSTable flush | ⬜ ← capacity checkpoint |
| M4 | Iterators + merged reads | ⬜ hardest correctness work |
| M5 | Compaction | ⬜ |
| M6 | Bloom filters | ⬜ |
| M7 | Benchmarks + cache + tuning | ⬜ |

### M2 remaining

```
1. RAII file handle (ctor + dtor)      ✅
2. Wal:: qualifiers                    ✅
3. put_u32 / put_u64 helpers           ✅
4. append() + sync()                   ✅  verified: 3 records → 72 bytes, correct on disk
5. Test — GTest fixture + temp dir     ✅
6. CRC32 — compute + backfill          ✅
7. Replay — length checks, ftruncate torn tail  ✅
8. Wire into DB, then kill -9 test     ✅
```

**M2 done when:** write 1000 keys, `kill -9` mid-run, restart, and every acknowledged key
is still there. **Met** — `tests/db_crash_test.cpp` forks a real child process
(`apps/crash_writer.cpp`), lets it write keys in an unbounded loop, sends it a genuine
`SIGKILL` ~20ms in, then restarts a `DB` over the same WAL and checks the recovered keys
form an exact contiguous prefix with correct values — no gaps, no corruption, no crash.

---

## Architecture

```
include/lsm/format.h   RecordType enum, kHeaderSize      — leaf header, depends on nothing
include/lsm/db.h       DB: public API + memtable + Wal member + sequence counter
include/lsm/wal.h      Wal: RAII file handle, append/sync/Replay; WalRecord struct
src/db.cpp             DB(wal_path) replays WAL; put/del append-then-mutate
src/wal.cpp            put_u32/put_u64/get_u32/get_u64/Crc32/write_all, anonymous namespace
apps/main.cpp          stub — no CLI yet
apps/crash_writer.cpp  helper process for the kill -9 test — writes keys forever, never exits cleanly
tests/db_test.cpp      6 tests: 5 original + WAL-restart recovery, TEST_F fixture + temp dir
tests/db_crash_test.cpp  real fork()+SIGKILL test against crash_writer — the M2 "done when" proof
tests/wal_test.cpp     10 tests: format, CRC32 (checked against zlib), replay, torn-tail truncation
```

`DB` is the coordinator; `Wal` is a **dumb byte sink with a known format** — it does no
lookups, holds no map, and makes no ordering decisions. The sequence counter belongs to
`DB`, because sequence numbers order *database* operations and must travel into SSTables
at M3, which `Wal` knows nothing about.

### WAL record format — do not change without updating `format.h` and this file

```
 offset  0       4              12          16            20   21
         +-------+--------------+-----------+--------------+----+---------+-----------+
         | CRC32 | Sequence     | Key Size  | Value Size   |Type|   Key   |   Value   |
         |  4B   |     8B       |    4B     |     4B       | 1B |  var    |   var     |
         +-------+--------------+-----------+--------------+----+---------+-----------+
         |<-4B-->|<------------------ header, 21B total ------------------>|
                 |<-------------------- CRC covers bytes 4..end ---------------------->|
```

Flat record stream — **not** LevelDB/RocksDB block framing. All integers little-endian.
`value_size` is always present (0 for tombstones) so the header is fixed-size.

---

## Invariants — do not break these

1. **WAL append must COMPLETE before the memtable is mutated.** That is what "write-ahead"
   means. Reversed, there is a window where a write is visible to readers but would vanish
   on crash. This gets accidentally reordered during refactors.
2. **`del` writes a tombstone unconditionally** — no `find`, no branching, no early return.
   *A delete is a write.* An early return on "key not in memtable" silently loses deletes
   once SSTables exist at M3. This took three attempts and an ASan crash to land in M1.
3. **Serialize field by field — never `memcpy` a struct to disk.** Struct padding is
   compiler-dependent, and uninitialised padding bytes written to a file are an ASan finding.
4. **Validate at the boundary, then cast without anxiety.** A `static_cast` that follows a
   bounds check is documentation; one without is a hope.
5. **Never `O_TRUNC`** when opening the WAL — it would wipe the log on every open.
   `O_WRONLY` is **not optional**: `O_RDONLY` is `0`, so omitting the access mode silently
   opens read-only and `open` still succeeds; every `write` then fails with `EBADF`.
6. **`write()` can return short.** Always loop. Retry on `EINTR`.
7. **Capture `errno` into a local immediately** after a failed syscall — argument evaluation
   order is unspecified and allocating a message string can clobber it.
8. **Destructors must never let an exception escape** (→ `std::terminate` during unwinding).
   Hence the two-path design: explicit `sync()` that throws, destructor as silent safety net.
9. **`get` and `scan` are `const`.** Load-bearing: `std::map::operator[]` is non-const
   because it inserts, so a `const get` makes the phantom-insert bug a compile error.
10. **Torn records can only ever be the last record** (append-only, single writer). Replay
    rejects when `remaining < kHeaderSize`, or when `key_size + value_size > remaining after
    header`, then verifies CRC — then `ftruncate` to the last good offset. **Truncation is
    mandatory**, not tidiness: new records append to EOF, so leftover garbage means every
    future replay stops there and silently loses everything after it.

---

## C++ concepts covered so far

CMake (targets, PUBLIC/PRIVATE, generator expressions, FetchContent), the compile/link model,
headers vs sources, ODR and implicit `inline`, references vs pointers, `const` member functions
and const-correctness, `const&` parameters, `enum class` vs plain enum (and `: uint8_t`
underlying types), encapsulation, `std::map` (`find`/`operator[]`/`at`), iterators and `end()`
as sentinel, range-based for with structured bindings, aggregate initialization,
`std::optional`, guard clauses, operator overloading, GoogleTest (`TEST`, `EXPECT_` vs
`ASSERT_`, AAA, `ASSERT_TRUE(has_value())` before `.value()`), ASan/UBSan output, **RAII**,
destructors, `= delete` on copy operations, `explicit`, anonymous namespaces and internal
linkage, member initializer lists, exceptions and stack unwinding, `std::system_error` /
`std::length_error`, bitwise `&` / `>>` and little-endian serialization, `static_cast` and
narrowing, `constexpr`, `reserve` vs `resize`, POSIX `open`/`write`/`fsync`/`close`, `errno`,
`ssize_t`, O_* flags, GoogleTest fixtures (`TEST_F`, `SetUp`/`TearDown`), `static` member
functions, function-local `static` variables and lazy one-time initialization, POSIX
`fork`/`execl`/`waitpid`/`kill`/`SIGKILL`, `ftruncate`.

### Not yet covered — explain these when they come up

Move semantics and `std::move`, smart pointers and ownership, RAII for non-container resources
beyond file handles, `std::string_view`, templates, inheritance and virtual dispatch (needed
for M4's iterator interface),
`std::filesystem` beyond `path`, namespaces.

**Deferred deliberately:** static factory methods (LevelDB's `Status`-returning pattern)
require move semantics to return by value — revisit at M4. `Memtable` was not split into its
own class; deferred to M3 when `DB` genuinely becomes a coordinator and the interface will be
obvious rather than guessed.

---

## Parked tech debt

Non-blocking. Pick up opportunistically.

- `Record::type` has no default member initialiser, so an uninitialised `Record` is representable
- `int fd_;` has no default initialiser — `= -1` would make "no file" a specific value; matters
  once a move constructor exists
- `Wal` constructor's `system_error` message passes `strerror(errno)`, duplicating what
  `.what()` already appends. Should be context: `"opening WAL " + path.string()`
- `Record`'s closing brace is mis-indented in `db.h`
- No `operator<<` for `KeyInfo`, so GoogleTest prints a hex dump on failure
- **No lexicographic-ordering test** (`"9"` vs `"10"` vs `"100"`). Worth adding **before M3** —
  the memtable's sort order and the SSTable's on-disk order must agree, and a mismatch causes
  silently wrong reads. LevelDB makes this explicit via a pluggable `Comparator`
- `DB test_db{};` vs `DB test_db;` inconsistent across tests
- No namespace anywhere, despite `include/lsm/` implying one
- `apps/main.cpp` is still an empty stub — no CLI
- README has no build instructions
- **TODO:** benchmark append with and without `fsync`, put both numbers in the README —
  first data point for M7. The throughput collapse is the *correct* result, not a bug
- The "temp dir per test" `SetUp`/`TearDown` fixture logic is now duplicated three times
  (`WalTest`, `DBTest`, `DBCrashTest`). Worth factoring into one shared test-util header once
  a fourth copy would otherwise appear — not before
- The lexicographic-vs-numeric key ordering issue flagged above is no longer hypothetical:
  `DBCrashTest` hit it directly (`scan()` returns `"key_10"` before `"key_2"`), and the test
  had to recover each key's numeric suffix and sort it separately rather than trust `scan()`'s
  order. Still waiting on a real `Comparator`/ordering decision before M3

---

## Reading

- **DDIA ch. 3** — the conceptual map
- **Database Internals (Petrov), Part I** — crash recovery and file formats
- **LevelDB `db/log_writer.cc` / `db/log_reader.cc`** — ~400 readable lines; block framing with
  per-record CRC. **Read after attempting, not before**
- **LevelDB `db/dbformat.h`** — the `ValueType` / `SequenceNumber` precedent for `format.h`
- `man 2 open`, `man 2 write`, `man 2 fsync` — section 2 is syscalls
- Dan Luu, *Files are hard*
