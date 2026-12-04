/* plzo_lz6_glue.h - forced into every lz6 source by plzo's Makefile
 * (-include), after the C library's own headers: lz6's allocations and its
 * getenv go to plzo's functions (pas/plzolz6.pas), which tell a failed
 * allocation from damage, and keep lz6's debugging switches (environment
 * variables) out of plzo's output. lz6 itself (vendor/lz6) is unchanged.
 * SPDX-License-Identifier: MIT */
#ifndef PLZO_LZ6_GLUE_H
#define PLZO_LZ6_GLUE_H
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
void *plzo_lz6_malloc(size_t n);
void *plzo_lz6_calloc(size_t n, size_t size);
void *plzo_lz6_realloc(void *p, size_t n);
void plzo_lz6_free(void *p);
char *plzo_lz6_getenv(const char *name);
#define malloc plzo_lz6_malloc
#define calloc plzo_lz6_calloc
#define realloc plzo_lz6_realloc
#define free plzo_lz6_free
#define getenv plzo_lz6_getenv
#endif
