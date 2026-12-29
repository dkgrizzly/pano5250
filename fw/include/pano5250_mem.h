/* SPDX-License-Identifier: MIT */
/* Pano5250 — Freestanding memory/string helper declarations */

#ifndef PANO5250_MEM_H
#define PANO5250_MEM_H

#include <stddef.h>
#include <stdint.h>

#if defined(__STDC_HOSTED__) && __STDC_HOSTED__
#include <string.h>
#else
void *memset(void *dst, int c, size_t n);
void *memcpy(void *dst, const void *src, size_t n);
void *memmove(void *dst, const void *src, size_t n);
int memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);
char *strncpy(char *dst, const char *src, size_t n);
#endif

#endif /* PANO5250_MEM_H */
