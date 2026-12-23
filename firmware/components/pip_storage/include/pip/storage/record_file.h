#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

// The plain-file half of storage.cpp, without ESP-IDF, so the host tests cover
// it: reading a record whole, and keeping one that doesn't load.
namespace pip::storage {

// More than the largest record Pip can write: a notes book at every limit is
// about 760 KB (test_large_notes checks it). A bigger file isn't Pip's.
inline constexpr size_t kMaxRecordBytes = 1024 * 1024;

// A file's whole contents. Empty when it's missing, can't be read to its end,
// or is larger than kMaxRecordBytes: never a part of it, which would look like
// a damaged record.
std::string read_file(const std::string &path);

// Renames a record's copies (`path`, .tmp and .bak) to <copy>.bad, so later
// saves can't delete them. For a record that's there but doesn't load.
// Returns how many copies it kept.
int set_aside(const std::string &path);

// Whether a flash block starts like one of LittleFS's first two: its superblock
// has the file system's name in it. True means the partition has held files.
inline constexpr size_t kSuperblockBytes = 64;
bool looks_like_littlefs(const uint8_t *block, size_t size);

}  // namespace pip::storage
