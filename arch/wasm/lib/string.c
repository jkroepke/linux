// SPDX-License-Identifier: GPL-2.0-only
/* memory.copy and memory.fill of wasm (bulk memory operations) */

#include <linux/types.h>
#include <linux/export.h>
#include <linux/string.h>

#undef memcpy
#undef memmove
#undef memset

void *memcpy(void *dest, const void *src, size_t n)
{
	__builtin_memcpy(dest, src, n);
	return dest;
}
EXPORT_SYMBOL(memcpy);

void *memmove(void *dest, const void *src, size_t n)
{
	__builtin_memmove(dest, src, n);
	return dest;
}
EXPORT_SYMBOL(memmove);

void *memset(void *s, int c, size_t n)
{
	__builtin_memset(s, c, n);
	return s;
}
EXPORT_SYMBOL(memset);
