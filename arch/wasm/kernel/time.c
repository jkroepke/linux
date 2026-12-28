// SPDX-License-Identifier: GPL-2.0-only
/*
 * Time is the monotonic clock of the host. The timer is a deadline that the
 * kernel compares with the clock where it can take an interrupt.
 */

#include <linux/init.h>
#include <linux/clocksource.h>
#include <linux/clockchips.h>
#include <linux/hardirq.h>
#include <linux/sched_clock.h>
#include <linux/timekeeping.h>
#include <linux/delay.h>
#include <linux/ptrace.h>
#include <linux/sched/clock.h>
#include <linux/sched/task_stack.h>
#include <asm/host.h>
#include <asm/irq_regs.h>

#ifdef CONFIG_SMP
#include <asm/pcpu.h>
#define timer_deadline	(wasm_pcpu()->deadline)
#else
static u64 timer_deadline = U64_MAX;
#endif

u64 wasm_clock_ns(void)
{
	/*
	 * To the nearest: the clocks of two CPUs differ by an offset that the
	 * host adds, and with it by a part of a nanosecond.
	 */
	return (u64)(wasm_host_now() * 1e6 + 0.5);
}

u64 sched_clock(void)
{
	return wasm_clock_ns();
}

static u64 wasm_clocksource_read(struct clocksource *cs)
{
	return wasm_clock_ns();
}

static struct clocksource wasm_clocksource = {
	.name	= "host",
	.rating	= 300,
	.read	= wasm_clocksource_read,
	.mask	= CLOCKSOURCE_MASK(64),
	.flags	= CLOCK_SOURCE_IS_CONTINUOUS,
};

static int wasm_timer_set_next_event(unsigned long delta,
				     struct clock_event_device *evt)
{
	timer_deadline = wasm_clock_ns() + delta;
	return 0;
}

static int wasm_timer_shutdown(struct clock_event_device *evt)
{
	timer_deadline = U64_MAX;
	return 0;
}

#ifdef CONFIG_SMP
static struct clock_event_device wasm_clockevents[NR_CPUS];
#define wasm_clockevent	wasm_clockevents[smp_processor_id()]
static const struct clock_event_device wasm_clockevent_template = {
#else
static struct clock_event_device wasm_clockevent = {
#endif
	.name			= "host",
	.features		= CLOCK_EVT_FEAT_ONESHOT,
	.rating			= 300,
	.set_next_event		= wasm_timer_set_next_event,
	.set_state_shutdown	= wasm_timer_shutdown,
	.set_state_oneshot	= wasm_timer_shutdown,
};

/* what the timer interrupt "interrupted" when it is taken in the kernel */
struct pt_regs wasm_kernel_regs;

/*
 * Runs the timer interrupt if it is due. Called with interrupts off; @user
 * says that it is taken at the end of a slice of user code.
 *
 * The tick needs the registers of the interrupt: without them it only
 * moves jiffies, and the timer wheel, the tick of the scheduler and the
 * accounting of CPU time never run (tick_nohz_handler()).
 */
void wasm_timer_poll(bool user)
{
	struct pt_regs *old;

	if (timer_deadline == U64_MAX || wasm_clock_ns() < timer_deadline)
		return;
	timer_deadline = U64_MAX;
	irq_enter();
	old = set_irq_regs(user ? current_pt_regs() : &wasm_kernel_regs);
	wasm_clockevent.event_handler(&wasm_clockevent);
	set_irq_regs(old);
	irq_exit();
}

/* How long idle may sleep: milliseconds, 0 for not at all, -1 for ever */
s64 wasm_timer_sleep_ms(void)
{
	u64 now;

	if (timer_deadline == U64_MAX)
		return -1;
	now = wasm_clock_ns();
	if (now >= timer_deadline)
		return 0;
	return div_u64(timer_deadline - now + NSEC_PER_MSEC - 1, NSEC_PER_MSEC);
}

void read_persistent_clock64(struct timespec64 *ts)
{
	*ts = ns_to_timespec64((u64)(wasm_host_realtime() * 1e6));
}

void wasm_timer_start(void)
{
#ifdef CONFIG_SMP
	wasm_clockevent = wasm_clockevent_template;
#endif
	wasm_clockevent.cpumask = cpumask_of(smp_processor_id());
	clockevents_config_and_register(&wasm_clockevent, NSEC_PER_SEC,
					1000, 0x7fffffff);
}

void __init time_init(void)
{
	clocksource_register_hz(&wasm_clocksource, NSEC_PER_SEC);
	wasm_timer_start();
}

void calibrate_delay(void)
{
	loops_per_jiffy = 1000000;
}
