// SPDX-License-Identifier: GPL-2.0-only
/*
 * The vdso of a process. This file is a program for arm64, not a part of the
 * wasm kernel: the build compiles it with --target=aarch64 and the kernel
 * maps the result into every process (kernel/vdso.c).
 *
 * A system call leaves the CPU emulator and its compiled code; the clock is
 * what programs ask most often. It is read here: CNTVCT_EL0 of the emulator
 * is the clock source of the kernel, and the page before this code has what
 * the timekeeper knows.
 */

#include "../../include/asm/vdso_data.h"

typedef __UINT64_TYPE__ u64;
typedef __UINT32_TYPE__ u32;
typedef __INT64_TYPE__ s64;

#define NSEC_PER_SEC	1000000000UL
#define TICK_NSEC	10000000	/* CONFIG_HZ is 100 */

#define __NR_clock_gettime	113
#define __NR_clock_getres	114
#define __NR_gettimeofday	169

struct timespec { s64 tv_sec; s64 tv_nsec; };
struct timeval { s64 tv_sec; s64 tv_usec; };
struct timezone { int tz_minuteswest; int tz_dsttime; };

/* the linker script puts it one page before the image */
extern const volatile struct wasm_vdso_data _vdso_data __attribute__((visibility("hidden")));

/* index + 1 of the clock id, 0: ask the kernel */
static const unsigned char clocks[12] = {
	[0] = WASM_VDSO_REALTIME + 1,
	[1] = WASM_VDSO_MONOTONIC + 1,
	[4] = WASM_VDSO_RAW + 1,
	[5] = WASM_VDSO_REALTIME_COARSE + 1,
	[6] = WASM_VDSO_MONOTONIC_COARSE + 1,
	[7] = WASM_VDSO_BOOTTIME + 1,
	[11] = WASM_VDSO_TAI + 1,
};

static inline long syscall2(long nr, long a, long b)
{
	register long x8 asm("x8") = nr;
	register long x0 asm("x0") = a;
	register long x1 asm("x1") = b;

	asm volatile("svc #0" : "+r"(x0) : "r"(x1), "r"(x8) : "memory");
	return x0;
}

static inline u64 counter(void)
{
	u64 v;

	asm volatile("mrs %0, cntvct_el0" : "=r"(v));
	return v;
}

/* with one CPU, a program never runs while the kernel is in the middle of an update */
#ifdef CONFIG_SMP
#define rmb()	asm volatile("dmb ishld" : : : "memory")
#else
#define rmb()	asm volatile("" : : : "memory")
#endif

static inline void read_clock(unsigned int c, struct timespec *ts)
{
	const volatile struct wasm_vdso_data *d = &_vdso_data;
	u64 sec, ns;
	u32 seq;

	do {
		seq = d->seq & ~1U;
		rmb();
		sec = d->ts[c].sec;
		ns = d->ts[c].nsec;
		if (c < WASM_VDSO_REALTIME_COARSE) {
			s64 delta = counter() - d->cycle_last;

			/* the clock of this CPU may be a bit behind the one that set it */
			if (delta > 0)
				ns += delta * (c == WASM_VDSO_RAW ? d->raw_mult : d->mult);
			ns >>= d->shift;
		}
		rmb();
	} while (seq != d->seq);

	if (ns >= NSEC_PER_SEC) {
		sec += ns / NSEC_PER_SEC;
		ns %= NSEC_PER_SEC;
	}
	ts->tv_sec = sec;
	ts->tv_nsec = ns;
}

int __kernel_clock_gettime(int clock, struct timespec *ts)
{
	unsigned int c;

	if ((unsigned int)clock >= sizeof(clocks) || !(c = clocks[clock]))
		return syscall2(__NR_clock_gettime, clock, (long)ts);
	read_clock(c - 1, ts);
	return 0;
}

int __kernel_gettimeofday(struct timeval *tv, struct timezone *tz)
{
	if (tv) {
		struct timespec ts;

		read_clock(WASM_VDSO_REALTIME, &ts);
		tv->tv_sec = ts.tv_sec;
		tv->tv_usec = (u64)ts.tv_nsec / 1000;
	}
	if (tz) {
		tz->tz_minuteswest = _vdso_data.tz_minuteswest;
		tz->tz_dsttime = _vdso_data.tz_dsttime;
	}
	return 0;
}

int __kernel_clock_getres(int clock, struct timespec *res)
{
	unsigned int c;

	if ((unsigned int)clock >= sizeof(clocks) || !(c = clocks[clock]))
		return syscall2(__NR_clock_getres, clock, (long)res);
	if (res) {
		res->tv_sec = 0;
		/* high resolution timers are on in every pod */
		res->tv_nsec = c - 1 < WASM_VDSO_REALTIME_COARSE ? 1 : TICK_NSEC;
	}
	return 0;
}

/* where a signal handler returns to, with the name that unwinders know */
__attribute__((naked)) void __kernel_rt_sigreturn(void)
{
	asm("mov x8, #139\n"
	    "svc #0");
}
