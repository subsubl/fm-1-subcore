/* SPDX-License-Identifier: GPL-3.0-only */
/* Freestanding stand-ins for the three libc headers tests/host.c includes. Only the surface host.c (and the
 * compiler's implicit calls) actually use is declared here; the implementations live in tests/sim/sim.c.
 * zig's wasm32-freestanding ships stdint.h/stddef.h/stdarg.h but no stdio/stdlib/string — hence this shim. */
#ifndef SIM_SHIM_STDIO_H
#define SIM_SHIM_STDIO_H
#include <stddef.h>

#define EOF (-1)

typedef struct sim_FILE FILE;                 /* opaque: a read cursor over the uploaded script, or a write capture */

extern FILE *stderr, *stdout;                 /* host.c fprintfs warnings to stderr; both discard in the sim */

int printf(const char *fmt, ...);             /* (the sim drops log lines: returns 0) */
int fprintf(FILE *f, const char *fmt, ...);   /* (to a capture FILE: appends formatted text) */
int fputc(int c, FILE *f);
size_t fwrite(const void *p, size_t sz, size_t n, FILE *f);
int snprintf(char *buf, size_t cap, const char *fmt, ...);
int sscanf(const char *s, const char *fmt, ...);   /* the subset host.c's read_script uses — see sim.c */
FILE *fopen(const char *name, const char *mode);
int fclose(FILE *f);
char *fgets(char *buf, int n, FILE *f);
int feof(FILE *f);
int fflush(FILE *f);
void perror(const char *s);                   /* (discarded) */

#endif
