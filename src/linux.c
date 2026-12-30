/* x86-64 Linux support for programs emitted by cox. These functions are
 * compiled into the runtime image at toolchain build time, never on a user's
 * machine during a Cox compilation. */
#include "runtime.h"

#include <stdint.h>
#include <string.h>

static inline long syscall3(long nr, long a, long b, long c) {
    long result;
    __asm__ volatile("syscall"
                     : "=a"(result)
                     : "0"(nr), "D"(a), "S"(b), "d"(c)
                     : "rcx", "r11", "memory");
    return result;
}

void *os_alloc(size_t size) {
    long result;
    register long flags __asm__("r10") = 0x22; /* MAP_PRIVATE | MAP_ANONYMOUS */
    register long fd __asm__("r8") = -1;
    register long offset __asm__("r9") = 0;
    __asm__ volatile("syscall"
                     : "=a"(result)
                     : "0"(9L), "D"(0L), "S"(size), "d"(3L),
                       "r"(flags), "r"(fd), "r"(offset)
                     : "rcx", "r11", "memory");
    return result < 0 ? NULL : (void *)result;
}

void os_free(void *addr, size_t size) {
    (void)syscall3(11, (long)addr, size, 0);
}

int64_t os_write(int fd, const void *buf, size_t size) {
    long n;
    do n = syscall3(1, fd, (long)buf, size); while (n == -4); /* EINTR */
    return n;
}

int64_t os_read(int fd, void *buf, size_t size) {
    long n;
    do n = syscall3(0, fd, (long)buf, size); while (n == -4);
    return n;
}

int os_open(const char *path) {
    long fd;
    do fd = syscall3(2, (long)path, 0, 0); while (fd == -4);
    return (int)fd;
}

void os_close(int fd) {
    (void)syscall3(3, fd, 0, 0);
}

int os_stdout_isatty(void) {
    char termios[64];
    return syscall3(16, 1, 0x5401, (long)termios) >= 0; // ioctl(TCGETS)
}
_Noreturn void os_exit(int code) {
    cx_flush();
    (void)syscall3(60, code, 0, 0);
    __builtin_unreachable();
}

/* GCC and Clang may lower aggregate operations to these even when building
 * freestanding code. Copy byte buffers without alignment assumptions. */
void *memcpy(void *dst, const void *src, size_t n) {
    void *out = dst;
    __asm__ volatile("rep movsb" : "+D"(dst), "+S"(src), "+c"(n) : : "memory");
    return out;
}

void *memmove(void *dst, const void *src, size_t n) {
    if ((uintptr_t)dst <= (uintptr_t)src) return memcpy(dst, src, n);
    while (n) {
        --n;
        ((unsigned char *)dst)[n] = ((const unsigned char *)src)[n];
    }
    return dst;
}

void *memset(void *dst, int byte, size_t n) {
    void *out = dst;
    __asm__ volatile("rep stosb" : "+D"(dst), "+c"(n) : "a"(byte) : "memory");
    return out;
}

int memcmp(const void *left, const void *right, size_t n) {
    const unsigned char *a = left, *b = right;
    for (size_t i = 0; i < n; ++i)
        if (a[i] != b[i]) return a[i] - b[i];
    return 0;
}

size_t strlen(const char *s) {
    const char *p = s;
    while (*p) ++p;
    return (size_t)(p - s);
}
