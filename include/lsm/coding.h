#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

// Little-endian serialization primitives, shared by every on-disk format in
// this engine: the WAL record, and from M3 the SSTable entry and index.
//
// One serializer, one parser. Both formats go through these functions, so
// byte order is decided in exactly one place and tested in exactly one place.

// Appends `v` to `buf` as little-endian bytes, least-significant byte first.
//
// The byte order lives in the loop rather than in the CPU's memory layout, so
// the output is identical on a big-endian host. That is a guarantee about the
// FILE FORMAT, not an implementation detail: a WAL or SSTable written on one
// architecture has to be readable on another.
void PutU32(std::string& buf, uint32_t v);
void PutU64(std::string& buf, uint64_t v);

// Reads a little-endian integer out of `buf` starting at `offset`. The inverse
// of PutU32/PutU64, built the same byte-at-a-time way for the same reason:
// never a reinterpret_cast of raw bytes onto an integer type, which would bake
// in the host's endianness and alignment rules instead of the format's.
//
// PRECONDITION: offset + 4 (GetU32) or offset + 8 (GetU64) <= buf.size().
// These functions TRUST the caller and will read out of bounds if it is wrong.
// Any length or offset that came off disk must be validated against the real
// file size BEFORE it reaches here — a corrupt SSTable footer has to produce a
// clean exception, not an out-of-bounds read.
uint32_t GetU32(const std::string& buf, std::size_t offset);
uint64_t GetU64(const std::string& buf, std::size_t offset);

// CRC-32/ISO-HDLC over [data, data + n).
//
// This is the "standard" CRC32: zlib, Ethernet, gzip, PNG, and (not
// coincidentally) LevelDB's own log format. Choosing the common variant means a
// record can be checked by hand against a reference implementation when
// something looks wrong — Python's zlib.crc32(b"...") must agree with this byte
// for byte — and leaves no ambiguity about which variant the read side has to
// reconstruct.
uint32_t Crc32(const char* data, std::size_t n);
