// MIT. Print the answer with the same formatting as the Cox program.
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

extern int64_t loop_case(uint32_t);
extern int64_t array_case(uint32_t);

int main(int argc, char **argv) {
    int64_t answer;
    if (argc == 2 && !strcmp(argv[1], "loop")) {
        answer = loop_case(2000000);
    } else if (argc == 2 && !strcmp(argv[1], "array")) {
        answer = array_case(200000);
    } else {
        fputs("usage: librust.so loop|array\n", stderr);
        return 2;
    }
    return printf("%" PRId64 "\n", answer) < 0;
}
