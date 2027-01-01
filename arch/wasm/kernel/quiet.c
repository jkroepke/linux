// SPDX-License-Identifier: GPL-2.0-only
/*
 * What several CPUs do while there is little to do.
 *
 * Each CPU is a thread of the host, and to wake one costs the computer more than
 * many a task does when it runs for a moment every now and then. The programs of
 * a Kubernetes node stay where its start has left them, on all CPUs, and wake each
 * other there.
 *
 * So the tasks of a quiet machine gather on one CPU: each goes there at the end of
 * a system call, where nothing of it is on a stack. They stay there, also if some
 * have to wait for each other, but not for long (wasm_spread()).
 */

#include <linux/cpumask.h>
#include <linux/math64.h>
#include <linux/sched.h>
#include <linux/smp.h>
#include <asm/host.h>
#include <asm/quiet.h>

/* the load is looked at this often, and is an average over about a second */
#define WASM_LOOK_NS	(100 * NSEC_PER_MSEC)
/*
 * The machine gets quiet when all of its CPUs together are busy for less than
 * this, and is so until they are for more than that: us per second. An idle node
 * needs some 100 ms.
 */
#define WASM_QUIET	(400 * USEC_PER_MSEC)
#define WASM_LOUD	(600 * USEC_PER_MSEC)
/* after a crowd it is not quiet for some 150 ms, or for as long as there is work */
#define WASM_CROWD	(450 * USEC_PER_MSEC)

/* Written by the CPU itself. Who reads it may see half of a change, once. */
struct wasm_rest {
	u64 slept;		/* ns, without the sleep of now */
	u64 since;		/* when that began, 0: it is awake */
} ____cacheline_aligned_in_smp;

static struct wasm_rest wasm_rest[NR_CPUS];

bool wasm_quiet __read_mostly;

static u64 wasm_load = USEC_PER_SEC;

/* There is more to do than the average knows */
void wasm_busy(void)
{
	WRITE_ONCE(wasm_load, max(READ_ONCE(wasm_load), WASM_CROWD));
	WRITE_ONCE(wasm_quiet, false);
}

/* This CPU goes to sleep: nobody waits for it */
void wasm_rests(u64 now)
{
	WRITE_ONCE(wasm_rest[smp_processor_id()].since, now);
	__this_cpu_write(wasm_crowd, 0);
}

/* It has slept since @since */
void wasm_rested(u64 since, u64 now)
{
	struct wasm_rest *r = &wasm_rest[smp_processor_id()];

	WRITE_ONCE(r->slept, r->slept + now - since);
	WRITE_ONCE(r->since, 0);
}

/* Is the machine quiet? At the end of a slice of user code */
void wasm_look(void)
{
	static u64 last, slept;
	u64 now = wasm_clock_ns(), then = READ_ONCE(last), sum = 0, span, load;
	s64 busy;
	int cpu;

	if ((s64)(now - then) < WASM_LOOK_NS || cmpxchg(&last, then, now) != then)
		return;
	for_each_online_cpu(cpu) {
		u64 since = READ_ONCE(wasm_rest[cpu].since);

		sum += READ_ONCE(wasm_rest[cpu].slept);
		if (since && since < now)
			sum += now - since;
	}
	span = now - then;
	busy = span * num_online_cpus();
	busy = clamp_t(s64, busy - (sum - slept), 0, busy);
	slept = sum;
	load = div64_u64((READ_ONCE(wasm_load) + div_u64(busy, NSEC_PER_USEC)) * USEC_PER_SEC,
			 USEC_PER_SEC + div_u64(span, NSEC_PER_USEC));
	WRITE_ONCE(wasm_load, load);
	WRITE_ONCE(wasm_quiet, load < (wasm_quiet ? WASM_LOUD : WASM_QUIET));
}

/*
 * The CPU where the current task should go on, or -1. CPU 0 has the devices and
 * wakes up for them anyway. Other CPUs ask it for each call of the host.
 */
int wasm_gather(void)
{
	const int cpu = 0;

	if (!READ_ONCE(wasm_quiet) || smp_processor_id() == cpu || !cpu_active(cpu) ||
	    !cpumask_test_cpu(cpu, current->cpus_ptr) || wasm_crowded(cpu))
		return -1;
	return cpu;
}
