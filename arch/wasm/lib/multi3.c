// SPDX-License-Identifier: GPL-2.0-only
/* 128-bit multiplication, which clang calls for (u128)a * b */

#include <linux/types.h>
#include <linux/export.h>

typedef unsigned __int128 wasm_u128;

static u64 mul64(u64 a, u64 b, u64 *high)
{
	u64 a0 = (u32)a, a1 = a >> 32;
	u64 b0 = (u32)b, b1 = b >> 32;
	u64 p00 = a0 * b0, p01 = a0 * b1, p10 = a1 * b0, p11 = a1 * b1;
	u64 mid = (p00 >> 32) + (u32)p01 + (u32)p10;

	*high = p11 + (p01 >> 32) + (p10 >> 32) + (mid >> 32);
	return (mid << 32) | (u32)p00;
}

wasm_u128 __multi3(wasm_u128 a, wasm_u128 b);
wasm_u128 __multi3(wasm_u128 a, wasm_u128 b)
{
	u64 alo = (u64)a, ahi = (u64)(a >> 64);
	u64 blo = (u64)b, bhi = (u64)(b >> 64);
	u64 high, low = mul64(alo, blo, &high);

	high += alo * bhi + ahi * blo;
	return ((wasm_u128)high << 64) | low;
}
EXPORT_SYMBOL(__multi3);
