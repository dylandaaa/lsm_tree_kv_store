#include "lsm/io.h"

#include <unistd.h>

#include <cerrno>
#include <system_error>

void WriteAll(int fd, const char* data, std::size_t n) {
    while (n > 0) {
        const ssize_t written = write(fd, data, n);
        if (written < 0) {
            if (errno == EINTR) {
                continue;  // interrupted by a signal before writing anything; retry
            }
            const int err = errno;  // capture before anything else can clobber it
            throw std::system_error{err, std::generic_category(), "WAL write"};
        }
        data += written;
        n -= static_cast<std::size_t>(written);
    }
}
