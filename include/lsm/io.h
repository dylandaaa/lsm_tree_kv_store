#pragma once

#include <cstddef>

// write() may write fewer bytes than requested (a "short write"), so loop
// until everything is out. Without this the log silently loses bytes.
// guarantees that all n bytes have been handed to kernel, needs a separate
// fsync
//
// throws std::system_error
void WriteAll(int fd, const char* data, std::size_t n);
