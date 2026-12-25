// SPDX-License-Identifier: GPL-2.0-only
/* The last object of the link: see sections.h */

#define S(sec, start, stop) \
	char stop[0] __attribute__((section(#sec), used, aligned(1)));
#include "sections.h"

#ifdef CONFIG_SMP
char __per_cpu_end[0] __attribute__((section(".data..percpu"), used, aligned(1)));
#endif
