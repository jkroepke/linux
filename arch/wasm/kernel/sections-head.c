// SPDX-License-Identifier: GPL-2.0-only
/* The first object of the link: see sections.h */

#define S(sec, start, stop) \
	char start[0] __attribute__((section(#sec), used, aligned(1)));
#include "sections.h"

#ifdef CONFIG_SMP
char __per_cpu_start[0] __attribute__((section(".data..percpu"), used, aligned(4096)));
char __per_cpu_load[0] __attribute__((section(".data..percpu"), used, aligned(4096)));
#endif
