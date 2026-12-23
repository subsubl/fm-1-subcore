/* SPDX-License-Identifier: GPL-3.0-only */
/* Freestanding stand-in for <stdlib.h>: the four entries tests/host.c references. Implementations in sim.c
 * over a never-freed bump arena (host.c only ever GROWS its wav buffer with realloc and never frees). */
#ifndef SIM_SHIM_STDLIB_H
#define SIM_SHIM_STDLIB_H

void *malloc(size_t n);
void *calloc(size_t n, size_t sz);
void *realloc(void *p, size_t n);
void free(void *p);                          /* (a no-op in the bump arena — host.c never frees) */

/* NOTE: exit is deliberately NOT _Noreturn here. The sim's exit() escapes the running coroutine via
 * asyncify_start_unwind — which only works if clang keeps exit()'s fall-through path instrumented. Marking it
 * _Noreturn made the compiler treat everything after start_unwind as unreachable and route control into the
 * trap (observed 2026-12-23: RuntimeError: unreachable at the end-of-script seam). host.c calls exit() as a
 * statement either way; the contract that matters is "control does not come back to continue the script". */
void exit(int code);
int atoi(const char *s);
char *getenv(const char *name);              /* (always NULL: the sim has no environment — DINGHY_PERF stays off) */

#endif
