// SPDX-License-Identifier: GPL-2.0-only
/*
 * User code on several CPUs under a kernel on one.
 *
 * CPU 0 is the thread of the kernel. The others are instances of the CPU
 * emulator in threads of their own, which run one job at a time: the user
 * code of one task until it enters the kernel. Meanwhile the task sleeps for
 * the scheduler, so nothing in the kernel is concurrent but the accessed and
 * dirty bits of page tables and the memory of user space. The emulators keep
 * their translations and their code coherent themselves (src/smp.rs there).
 */

#include <linux/init.h>
#include <linux/sched.h>
#include <linux/sched/signal.h>
#include <linux/sched/stat.h>
#include <linux/sched/cputime.h>
#include <linux/kernel_stat.h>
#include <asm/cpu.h>
#include <asm/host.h>
#include <asm/mmu_context.h>
#include <asm/usercpu.h>

/* struct Ctl of src/smp.rs, in the last 64 KiB of the memory of each CPU */
struct a64_ctl {
	u32 magic;
	u32 state;		/* 0 idle, 1 a job, 2 done */
	u32 regs, pgd, asid, budget;
	u32 kick;
	u32 event;
	u32 info;
	u32 running;
};

#define A64_CTL(cpu)	((struct a64_ctl *)(((cpu) + 1UL) * A64_CPU_END - 0x10000))
#define A64_CTL_MAGIC	0x61363463
/* in the area of CPU 0: a bit per CPU whose job is done, set by the CPU */
#define A64_DONE	((u32 *)(A64_CPU_END - 0x10000 + 0xff4))

/* what one job may run: then the task has to compete again */
#define JOB_BUDGET	3000000
/* a task that enters the kernel more often than this stays on CPU 0 */
#define MIN_RUN		20000

unsigned int wasm_nr_cpus = 1;
static struct task_struct *owner[WASM_MAX_CPUS];
/* tasks whose job is done and that did not run since */
static u32 back;
static unsigned int limit = WASM_MAX_CPUS;
static unsigned int min_run = MIN_RUN;

static int __init user_cpus_setup(char *s)
{
	return kstrtouint(s, 0, &limit) == 0;
}
__setup("wasm.cpus=", user_cpus_setup);
static int __init user_min_run_setup(char *s)
{
	return kstrtouint(s, 0, &min_run) == 0;
}
__setup("wasm.min_run=", user_min_run_setup);

static int __init wasm_user_cpus_init(void)
{
	while (wasm_nr_cpus < min(limit, WASM_MAX_CPUS) &&
	       __atomic_load_n(&A64_CTL(wasm_nr_cpus)->magic, __ATOMIC_SEQ_CST) == A64_CTL_MAGIC)
		wasm_nr_cpus++;
	return 0;
}
early_initcall(wasm_user_cpus_init);

/* The task ran this many instructions and entered the kernel */
void wasm_user_ran(u32 instructions)
{
	u32 *avg = &current->thread.run_avg;

	*avg = (*avg * 7 + min(instructions, 1000000U)) / 8;
}

static int free_cpu(void)
{
	unsigned int cpu = current->thread.user_cpu;

	if (cpu && cpu < wasm_nr_cpus && !owner[cpu])
		return cpu;
	for (cpu = 1; cpu < wasm_nr_cpus; cpu++)
		if (!owner[cpu])
			return cpu;
	return 0;
}

/* Should the user code of current go to another CPU? */
bool wasm_user_offload(void)
{
	return wasm_nr_cpus > 1 && nr_running() > 1 &&
	       current->thread.run_avg >= min_run && free_cpu();
}

bool wasm_user_done(void)
{
	return __atomic_load_n(A64_DONE, __ATOMIC_SEQ_CST) != 0;
}

/* CPUs are done with their job: their tasks go on */
void wasm_user_poll(void)
{
	u32 done;

	if (wasm_nr_cpus == 1 || !wasm_user_done())
		return;
	wasm_cpu_info->pending = 0;
	done = __atomic_exchange_n(A64_DONE, 0, __ATOMIC_SEQ_CST);
	while (done) {
		int cpu = __ffs(done);

		done &= done - 1;
		if (owner[cpu]) {
			back |= 1U << cpu;
			wake_up_process(owner[cpu]);
		}
	}
	set_tsk_need_resched(current);
}

struct task_struct *wasm_user_back(void)
{
	return back ? owner[__ffs(back)] : NULL;
}

/* Runs the user code of current on another CPU: enum a64_event */
int wasm_user_remote(struct pt_regs *regs)
{
	int cpu = free_cpu();
	struct a64_ctl *c = A64_CTL(cpu);
	struct a64_info *info = (struct a64_info *)(unsigned long)c->info;
	u64 before = info->icount, start = wasm_clock_ns();
	u32 ran;

	owner[cpu] = current;
	current->thread.user_cpu = cpu;
	c->regs = WASM_PTR(regs);
	wasm_mm_ids(current->mm, &c->pgd, &c->asid);
	c->budget = JOB_BUDGET;
	__atomic_store_n(&c->kick, 0, __ATOMIC_SEQ_CST);
	__atomic_store_n(&c->state, 1, __ATOMIC_SEQ_CST);
	__builtin_wasm_memory_atomic_notify((int *)&c->state, 1);

	for (;;) {
		bool sig = signal_pending(current) || test_thread_flag(TIF_NOTIFY_RESUME);

		if (sig)
			__atomic_store_n(&c->kick, 1, __ATOMIC_SEQ_CST);
		set_current_state(sig ? TASK_UNINTERRUPTIBLE : TASK_INTERRUPTIBLE);
		if (__atomic_load_n(&c->state, __ATOMIC_SEQ_CST) == 2)
			break;
		schedule();
	}
	__set_current_state(TASK_RUNNING);
	c->state = 0;
	back &= ~(1U << cpu);
	owner[cpu] = NULL;

	ran = info->icount - before;
	wasm_user_ran(ran);
	account_user_time(current, wasm_clock_ns() - start);
	/* what the handlers of the event look at */
	wasm_cpu_info->addr = info->addr;
	wasm_cpu_info->access = info->access;
	wasm_cpu_info->insn = info->insn;
	return c->event;
}
