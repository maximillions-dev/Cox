#ifndef COX_COMPILER_H
#define COX_COMPILER_H
#include "ir.h"
#include <sys/types.h>
int is_source(dev_t dev, ino_t ino);

// Compilation owns all source, symbol and IR storage until compiler_free().
enum { MODE_NORMAL, MODE_TEST, MODE_CHECK, MODE_EVAL, MODE_EACH };
Program *compile(const char *path, int mode);
void compiler_free(void);
int select_export(Program *p, const char *name);
int show_standard(const char *filter);
int show_exports(FILE *out);
void verify(Program *p);
void optimize(Program *p);
void disassemble(const Program *p, FILE *f);
#endif
