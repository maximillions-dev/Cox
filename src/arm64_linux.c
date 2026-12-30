/* Linux AArch64 platform layer for the embedded, freestanding runtime.
 * This file is compiled once by tools/arm64-runtime.sh. */
#include "runtime.h"
#include <string.h>

enum {
    NR_ioctl = 29, NR_openat = 56, NR_close = 57, NR_read = 63,
    NR_write = 64, NR_exit_group = 94, NR_munmap = 215, NR_mmap = 222
};

static inline long syscall3(long nr, long a, long b, long c) {
    register long n __asm__("x8") = nr;
    register long x __asm__("x0") = a;
    register long y __asm__("x1") = b;
    register long z __asm__("x2") = c;
    __asm__ volatile("svc #0" : "+r"(x) : "r"(n), "r"(y), "r"(z) : "memory", "cc");
    return x;
}

void *os_alloc(size_t size) {
    register long n __asm__("x8") = NR_mmap;
    register long x __asm__("x0") = 0;
    register long len __asm__("x1") = (long)size;
    register long prot __asm__("x2") = 3;       /* PROT_READ | PROT_WRITE */
    register long flags __asm__("x3") = 0x22;   /* MAP_PRIVATE | MAP_ANONYMOUS */
    register long fd __asm__("x4") = -1;
    register long offset __asm__("x5") = 0;
    __asm__ volatile("svc #0" : "+r"(x)
                     : "r"(n), "r"(len), "r"(prot), "r"(flags), "r"(fd), "r"(offset)
                     : "memory", "cc");
    return x < 0 ? NULL : (void *)x;
}

void os_free(void *addr, size_t size) {
    (void)syscall3(NR_munmap, (long)addr, (long)size, 0);
}

int64_t os_write(int fd, const void *buf, size_t size) {
    long n;
    do n = syscall3(NR_write, fd, (long)buf, (long)size); while (n == -4);
    return n;
}

int64_t os_read(int fd, void *buf, size_t size) {
    long n;
    do n = syscall3(NR_read, fd, (long)buf, (long)size); while (n == -4);
    return n;
}

int os_open(const char *path) {
    long fd;
    /* AT_FDCWD and O_RDONLY. openat ignores mode without O_CREAT or O_TMPFILE. */
    do fd = syscall3(NR_openat, -100, (long)path, 0); while (fd == -4);
    return (int)fd;
}

void os_close(int fd) {
    (void)syscall3(NR_close, fd, 0, 0);
}

int os_stdout_isatty(void) {
    char termios[64];
    return syscall3(NR_ioctl, 1, 0x5401, (long)termios) >= 0; /* TCGETS */
}

_Noreturn void os_exit(int code) {
    cx_flush();
    (void)syscall3(NR_exit_group, code, 0, 0);
    __builtin_unreachable();
}

/* Byte operations required by the compiler and runtime. */
void *memcpy(void *dst, const void *src, size_t n) {
    unsigned char *d = dst;
    const unsigned char *s = src;
    for (size_t i = 0; i < n; ++i) d[i] = s[i];
    return dst;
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
    unsigned char *d = dst;
    for (size_t i = 0; i < n; ++i) d[i] = (unsigned char)byte;
    return dst;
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
