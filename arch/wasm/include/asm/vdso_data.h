/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _ASM_WASM_VDSO_DATA_H
#define _ASM_WASM_VDSO_DATA_H

/*
 * The page before the vdso in every process ("[vvar]"), written by the
 * kernel at every update of the timekeeper (kernel/vdso.c) and read by the
 * arm64 code of the vdso (kernel/vdso/vdso.c). The clock is CNTVCT_EL0 of the
 * CPU emulator, which is the clock source of the kernel: nanoseconds of the
 * monotonic clock of the host.
 *
 * This file is compiled for wasm64 and for aarch64: fixed types only.
 */

struct wasm_vdso_ts {
	__UINT64_TYPE__	sec;
	__UINT64_TYPE__	nsec;		/* shifted for the clocks that read the counter */
};

enum {
	WASM_VDSO_REALTIME,
	WASM_VDSO_MONOTONIC,
	WASM_VDSO_BOOTTIME,
	WASM_VDSO_TAI,
	WASM_VDSO_RAW,			/* with raw_mult */
	WASM_VDSO_REALTIME_COARSE,
	WASM_VDSO_MONOTONIC_COARSE,
	WASM_VDSO_CLOCKS,
};

struct wasm_vdso_data {
	__UINT32_TYPE__	seq;		/* odd while the kernel writes */
	__UINT32_TYPE__	shift;
	__UINT32_TYPE__	mult;
	__UINT32_TYPE__	raw_mult;
	__UINT64_TYPE__	cycle_last;
	struct wasm_vdso_ts ts[WASM_VDSO_CLOCKS];
	__INT32_TYPE__	tz_minuteswest;
	__INT32_TYPE__	tz_dsttime;
};

#endif
