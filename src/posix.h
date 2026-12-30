/* Shared POSIX services. Include in exactly one host translation unit. */
#include "runtime.h"
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int os_stdout_isatty(void) { return isatty(1); }
void *os_alloc(size_t n) { return malloc(n); }
void os_free(void *p, size_t n) { (void)n; free(p); }
int64_t os_write(int fd, const void *data, size_t n) {
    ssize_t r;
    do { r = write(fd, data, n); } while (r < 0 && errno == EINTR);
    return r;
}
int64_t os_read(int fd, void *data, size_t n) {
    ssize_t r;
    do { r = read(fd, data, n); } while (r < 0 && errno == EINTR);
    return r;
}
int os_open(const char *path) {
    int fd;
    do { fd = open(path, O_RDONLY); } while (fd < 0 && errno == EINTR);
    return fd;
}
void os_close(int fd) { close(fd); }
_Noreturn void os_exit(int status) { exit(status); }

