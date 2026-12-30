// Linux process timing in isolation, with a small parent for wait4 accounting.
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <errno.h>
#include <dirent.h>
#include <string.h>

static long top_pss, top_rss;
static int samples, processes;
// Used in separate, untimed runs. One process group contains the tool and
// any workers that stay in that group. Only the largest simultaneous PSS
// sum is retained. Pages shared across processes are proportionally charged.
static void sample(pid_t group) {
    DIR *dir = opendir("/proc");
    if (!dir) {
        perror("opendir");
        exit(2);
    }
    long total = 0;
    int n = 0;
    struct dirent *d;
    while ((d = readdir(dir))) {
        pid_t pid = atoi(d->d_name);
        if (pid <= 0 || getpgid(pid) != group)
            continue;
        char file[80], line[256];
        snprintf(file, sizeof file, "/proc/%d/smaps_rollup", pid);
        FILE *f = fopen(file, "r");
        if (!f)
            continue;
        long pss = 0, rss = 0;
        while (fgets(line, sizeof line, f)) {
            if (!strncmp(line, "Rss:", 4))
                rss = atol(line + 4);
            if (!strncmp(line, "Pss:", 4)) {
                pss = atol(line + 4);
                break;
            }
        }
        fclose(f);
        if (rss > top_rss)
            top_rss = rss;
        if (rss)
            n++;
        total += pss;
    }
    closedir(dir);
    if (total > top_pss)
        top_pss = total;
    if (n > processes)
        processes = n;
    if (n)
        samples++;
}

static double now(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t)) {
        perror("clock_gettime");
        exit(2);
    }
    return t.tv_sec * 1000.0 + t.tv_nsec / 1e6;
}
static double ms(struct timeval t) { return t.tv_sec * 1000.0 + t.tv_usec / 1e3; }
int main(int argc, char **argv) {
    if (argc < 2)
        return 2;
    int status = 0, profile = getenv("CLOCK_PROFILE") != NULL;
    struct rusage u;
    double t = now();
    pid_t child = fork();
    if (child < 0) {
        perror("fork");
        return 2;
    }
    if (child == 0) {
        if (profile)
            setpgid(0, 0);
        execvp(argv[1], argv + 1);
        perror(argv[1]);
        _exit(127);
    }
    if (profile)
        setpgid(child, child);
    for (;;) {
        int got = wait4(child, &status, profile ? WNOHANG : 0, &u);
        if (got > 0)
            break;
        if (got < 0) {
            if (errno == EINTR)
                continue;
            perror("wait4");
            return 2;
        }
        sample(child);
        if (samples > 20)
            usleep(400);
    }
    if (profile)
        fprintf(stderr, "\nMEM %ld %ld %d %d\n", top_pss, top_rss, samples, processes);
    double dt = now() - t;
    fprintf(stderr, "\nCLOCK %.6f %.6f %.6f %ld %ld %ld\n", dt, ms(u.ru_utime), ms(u.ru_stime),
            u.ru_maxrss, u.ru_minflt, u.ru_majflt);
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}
