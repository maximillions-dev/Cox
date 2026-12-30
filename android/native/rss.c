// One timing wrapper for Cox AOT, Rust AOT, the compiler and the VM.
#define _POSIX_C_SOURCE 200809L
#undef main
#include <inttypes.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>

// VmHWM belongs to this address space. Unlike getrusage().ru_maxrss, it
// excludes the Java launcher memory inherited between fork and exec.
static void report_rss(void) {
    FILE *status = fopen("/proc/self/status", "r");
    if (!status) return;
    char line[256];
    while (fgets(line, sizeof(line), status)) {
        unsigned long kib;
        if (sscanf(line, "VmHWM: %lu kB", &kib) == 1 && kib > 0) {
            fprintf(stderr, "COX_RSS_KIB=%lu\n", kib);
            break;
        }
    }
    fclose(status);
}

// An exit hook also runs when the VM calls exit() directly.
__attribute__((constructor))
static void install_reporter(void) {
    atexit(report_rss);
}

extern int bench_program(int argc, char **argv);

static uint64_t ticks(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t) != 0) exit(121);
    return (uint64_t)t.tv_sec * 1000000000 + (uint64_t)t.tv_nsec;
}

int main(int argc, char **argv) {
    uint64_t start = ticks();
    int result = bench_program(argc, argv);
    if (fflush(stdout)) return 122;
    uint64_t elapsed = ticks() - start;
    fprintf(stderr, "COX_NS=%" PRIu64 "\n", elapsed);
    return result;
}
