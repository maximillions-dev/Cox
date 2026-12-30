#define _POSIX_C_SOURCE 200809L
#include "compiler.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define VERSION "0.6.0-dev"
#ifdef COX_NATIVE
#define TARGET "vm + linux-x86_64 + linux-arm64"
#else
#define TARGET "vm"
#endif

static void usage(FILE *out) {
    fputs("cox " VERSION " (" TARGET ")\n\n"
          "  cox run FILE [ARGS...]   Compile and run in memory\n"
          "  cox eval EXPR [ARGS...]  Evaluate one expression and print its value\n"
          "  cox each EXPR [ARGS...]  Evaluate per input line (it = line, nr = 1-based number)\n"
#ifdef COX_NATIVE
          "  cox build FILE [-o BIN]  Write a standalone Linux executable\n"
          "    --target arm64|x86_64  Select architecture (default host)\n"
          "    --export NAME -o FILE.o  Compile an exported function for a library\n"
          "    --object -o FILE.o     Emit a relocatable object for a POSIX host\n"
          "  cox build --each EXPR -o BIN  Compile a line filter (--eval also works)\n"
#endif
          "  cox std [NAME]           List functions or show examples for math, lists, ...\n"
          "  cox exports FILE         Print the typed library interface as JSON\n"
          "  cox check FILE           Type-check a program or library\n"
          "  cox test FILE            Run embedded tests\n"
          "  cox ir FILE              Show verified instructions\n"
          "  cox new FILE             Start a new .cox source file\n"
          "  cox --version            Print version and targets\n\n"
          "Use - for a source file on stdin. Example:\n"
          "  printf '2\\nbad\\n4\\n' | cox each '(parse_int(it) or continue) * 2'\n", out);
}
static int io_error(const char *name) {
    fprintf(stderr, "cox: %s: %s\n", name, strerror(errno));
    return 1;
}
static int starter(const char *path) {
    FILE *out = fopen(path, "wx");
    if (!out) return io_error(path);
    int ok = fputs(
        "fn greeting(name: str) -> str {\n"
        "    return \"Hello, \" + name + \"!\"\n"
        "}\n\n"
        "fn main() {\n"
        "    let name = get(args(), 0) or \"world\"\n"
        "    name |> greeting() |> println()\n"
        "}\n\n"
        "test \"greeting\" {\n"
        "    assert(greeting(\"Cox\") == \"Hello, Cox!\")\n"
        "}\n", out) >= 0;
    if (fclose(out) || !ok) return io_error(path);
    return 0;
}
#ifdef COX_NATIVE
// Only an existing Cox image is eligible for replacement. This includes the
// default path when a source file happens to be called cox.cox.
static int previous_build(const char *path) {
    unsigned char header[240];
    FILE *file = fopen(path, "rb");
    if (!file) return 0;
    int ok = fread(header, 1, sizeof(header), file) == sizeof(header)
          && !memcmp(header, "\177ELF", 4) && (!memcmp(header + 232, "COX-ELF1", 8) || !memcmp(header + 232, "COX-OBJ1", 8));
    fclose(file);
    return ok;
}
static int build(const char *src, const char *dest, int mode, int arm, int object, const char *symbol) {
    Program *p = compile(src, symbol ? MODE_CHECK : mode);
    if (symbol && !select_export(p, symbol)) return 1;
    char *default_path = NULL;
    if (!dest) {
        const char *base = strrchr(src, '/');
        base = base ? base + 1 : src;
        size_t n = strlen(base);
        if (n > 4 && !strcmp(base + n - 4, ".cox")) {
            default_path = strndup(base, n - 4);
            if (!default_path) return io_error(src);
            dest = default_path;
        } else dest = "a.out";
    }
    struct stat st;
    int status = 1;
    if (!lstat(dest, &st)) {
        if (!S_ISREG(st.st_mode) || is_source(st.st_dev, st.st_ino) || !previous_build(dest)) {
            fprintf(stderr, "cox: refusing to overwrite '%s' (choose another -o path)\n", dest);
            goto done;
        }
    } else if (errno != ENOENT) { io_error(dest); goto done; }

    // A failed compilation or short write must leave the previous build intact.
    char *tmp = malloc(strlen(dest) + 16);
    if (!tmp) { io_error(dest); goto done; }
    sprintf(tmp, "%s.tmp.XXXXXX", dest);
    int fd = mkstemp(tmp);
    if (fd < 0) { io_error(dest); free(tmp); goto done; }
    FILE *out = fdopen(fd, "wb");
    if (!out) { io_error(dest); close(fd); }
    else {
        int ok = arm ? arm64_emit(p, out, object) : native_emit(p, out, object);
        mode_t mask = umask(0);
        umask(mask);
        if (ok && (fflush(out) || fchmod(fd, (object ? 0644 : 0755) & ~mask))) { io_error(dest); ok = 0; }
        if (fclose(out)) { io_error(dest); ok = 0; }
        if (ok) {
            if (rename(tmp, dest)) io_error(dest);
            else status = 0;
        }
    }
    if (status) unlink(tmp);
    free(tmp);
done:
    free(default_path);
    return status;
}
#endif

#ifdef COX_NATIVE
static int build_args(int argc, char **argv) {
#if defined(__aarch64__)
    int arm = 1;
#else
    int arm = 0;
#endif
    int object = 0, mode = MODE_NORMAL, target = 0;
    const char *src = NULL, *dest = NULL, *symbol = NULL;
    for (int k = 2; k < argc; k++) {
        const char *arg = argv[k];
        if (!strcmp(arg, "-o") && !dest && k+1 < argc) dest = argv[++k];
        else if (!strcmp(arg, "--object") && !object) object = 1;
        else if (!strcmp(arg, "--export") && !symbol && k+1 < argc) symbol = argv[++k];
        else if (!strcmp(arg, "--target") && !target && k+1 < argc) {
            const char *name = argv[++k];
            target = 1;
            if (!strcmp(name, "arm64") || !strcmp(name, "aarch64") ||
                !strcmp(name, "linux-arm64") || !strcmp(name, "aarch64-linux")) arm = 1;
            else if (!strcmp(name, "x86_64") || !strcmp(name, "x86-64") ||
                     !strcmp(name, "linux-x86_64") || !strcmp(name, "x86_64-linux")) arm = 0;
            else {
                fprintf(stderr,"cox: unknown target '%s' (use arm64 or x86_64)\n",name);
                return 2;
            }
        } else if ((!strcmp(arg, "--each") || !strcmp(arg, "--eval")) && !src && k+1 < argc) {
            mode = !strcmp(arg, "--each") ? MODE_EACH : MODE_EVAL;
            src = argv[++k];
        } else if (!src && (arg[0] != '-' || !arg[1])) src = arg;
        else { usage(stderr); return 2; }
    }
    if (symbol && mode != MODE_NORMAL) { usage(stderr); return 2; }
    if (symbol) object = 1;
    if (!src || ((object || mode != MODE_NORMAL) && !dest)) {
        fputs("cox: build expects a source. Objects and expressions require -o FILE\n",stderr);
        return 2;
    }
    return build(src,dest,mode,arm,object,symbol);
}
#endif

static int dispatch(int argc, char **argv) {
    if (argc == 1 || !strcmp(argv[1], "-h") || !strcmp(argv[1], "--help")) {
        usage(stdout); return 0;
    }
    const char *cmd = argv[1];
    if (!strcmp(cmd, "--version") || !strcmp(cmd, "-V")) {
        puts("cox " VERSION " (" TARGET ")"); return 0;
    }
    if (!strcmp(cmd, "std") && argc <= 3) return show_standard(argv[2]);
    if (argc < 3) { usage(stderr); return 2; }
    const char *path = argv[2];
    if (!strcmp(cmd, "run") || !strcmp(cmd, "each") || !strcmp(cmd, "eval")) {
        int mode = !strcmp(cmd, "run") ? MODE_NORMAL :
                   !strcmp(cmd, "each") ? MODE_EACH : MODE_EVAL;
        return vm_run(compile(path, mode), argc - 2, argv + 2);
    }
    if (!strcmp(cmd, "build")) {
#ifdef COX_NATIVE
        return build_args(argc, argv);
#else
        fputs("cox: this build supports the VM only\n", stderr);
        return 2;
#endif
    }
    if (argc == 3) {
        if (!strcmp(cmd, "exports")) { compile(path, MODE_CHECK); return show_exports(stdout) ? 0 : 1; }
        if (!strcmp(cmd, "new")) return starter(path);
        if (!strcmp(cmd, "check")) { compile(path, MODE_CHECK); return 0; }
        if (!strcmp(cmd, "ir")) { disassemble(compile(path, MODE_CHECK), stdout); return 0; }
        if (!strcmp(cmd, "test")) return vm_run(compile(path, MODE_TEST), 1, argv + 2);
    }
    usage(stderr);
    return 2;
}

int main(int argc, char **argv) {
    atexit(compiler_free);
    int status = dispatch(argc, argv);
    // A full filesystem can make even a successful exports command lose its
    // entire JSON response during the implicit flush at process exit.
    if (fflush(stdout) == EOF || ferror(stdout)) {
        fputs("cox: cannot write to standard output\n", stderr);
        return 1;
    }
    return status;
}
