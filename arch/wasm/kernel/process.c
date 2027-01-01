// SPDX-License-Identifier: GPL-2.0-only
/*
 * Tasks. Every task of the kernel has a stack of the wasm engine of its own:
 * a switch suspends one and resumes another in the host (JavaScript Promise
 * Integration today, behind wasm_host_switch() and wasm_task_entry()).
 */

#include <linux/sched.h>
#include <linux/sched/task.h>
#include <linux/sched/task_stack.h>
#include <linux/sched/debug.h>
#include <linux/cpu.h>
#include <linux/ptrace.h>
#include <linux/reboot.h>
#include <linux/pm.h>
#include <linux/tick.h>
#include <linux/elfcore.h>
#include <linux/init_task.h>
#include <asm/host.h>
#include <asm/cpu.h>
#include <asm/switch_to.h>
#include <asm/processor.h>
#include <asm/traps.h>

#ifdef CONFIG_SMP
#define wasm_last_task	(wasm_pcpu()->last_task)
#else
struct task_struct *wasm_current = &init_task;
static struct task_struct *wasm_last_task;
#endif

unsigned long wasm_boot_stack(void);
unsigned long wasm_switch_prepare(struct task_struct *prev, unsigned long sp,
				  struct task_struct *next);
struct task_struct *wasm_switch_last(void);
void wasm_task_entry(void);

unsigned long wasm_boot_stack(void)
{
	return (unsigned long)init_stack + THREAD_SIZE;
}

/* called by __switch_to (entry.S): returns the stack pointer of next */
unsigned long wasm_switch_prepare(struct task_struct *prev, unsigned long sp,
				  struct task_struct *next)
{
	prev->thread.sp = sp;
	wasm_last_task = prev;
	wasm_current = next;
#ifdef CONFIG_SMP
	if (next->thread.stack_cpu != smp_processor_id()) {
		/* no stack here, or an old one that it has left */
		wasm_host_task_free(WASM_PTR(next));
		if (next->thread.stack_cpu >= 0)
			next->thread.sp = (unsigned long)task_pt_regs(next) & ~15UL;
		next->thread.stack_cpu = smp_processor_id();
	}
#endif
	return next->thread.sp;
}

void wasm_switch(struct task_struct *prev, struct task_struct *next);
void wasm_switch(struct task_struct *prev, struct task_struct *next)
{
	wasm_host_switch(WASM_PTR(prev), WASM_PTR(next));
}

void wasm_switch_final(struct task_struct *next);
void wasm_switch_final(struct task_struct *next)
{
	wasm_host_switch_last(WASM_PTR(next));
}

/* The task that is switched away from has exited: its stack can go */
int wasm_switch_dead(void);
int wasm_switch_dead(void)
{
	return READ_ONCE(wasm_last_task->__state) == TASK_DEAD;
}

struct task_struct *wasm_switch_last(void)
{
	return wasm_last_task;
}

/*
 * The first code of a new task, on a new stack of the engine. The host calls
 * this export when a task that never ran is switched to; current and the
 * stack pointer are set already.
 */
__visible void wasm_task_entry(void)
{
	int (*fn)(void *) = current->thread.kthread_fn;
	bool pending = IS_ENABLED(CONFIG_SMP) && test_thread_flag(TIF_SIGPENDING);

	if (IS_ENABLED(CONFIG_WASM_SNAPSHOT) && unlikely(wasm_resume_pending)) {
		/* the task that took the snapshot goes on in a new kernel */
		wasm_resume_kernel();
		wasm_user_loop();
	}
	schedule_tail(wasm_last_task);
#ifdef CONFIG_SMP
	/* it may come here again on another CPU */
	current->set_child_tid = NULL;
	WRITE_ONCE(current->thread.movable, false);
#endif
	/*
	 * Then it may come from a system call that a signal has ended. For a new
	 * task, schedule_tail() forgets a signal that is gone since, but the call
	 * has to start again.
	 */
	if (pending)
		set_thread_flag(TIF_SIGPENDING);
	if (fn) {
		current->thread.kthread_fn = NULL;
		fn(current->thread.kthread_arg);
		/* a kernel thread that returns has loaded a user program */
	}
	wasm_user_loop();
}

int copy_thread(struct task_struct *p, const struct kernel_clone_args *args)
{
	struct pt_regs *regs = task_pt_regs(p);

#ifdef CONFIG_SMP
	p->thread.stack_cpu = -1;
	p->thread.movable = false;
#endif
	/* the stack is empty: the task starts in wasm_task_entry() */
	p->thread.sp = (unsigned long)regs & ~15UL;

	if (unlikely(args->fn)) {
		memset(regs, 0, sizeof(*regs));
		p->thread.kthread_fn = args->fn;
		p->thread.kthread_arg = args->fn_arg;
		return 0;
	}

	p->thread.kthread_fn = NULL;
	*regs = *current_pt_regs();
	regs->regs[0] = 0;
	if (args->stack)
		regs->sp = args->stack;
	if (args->flags & CLONE_SETTLS)
		regs->cpu.tpidr = args->tls;
	return 0;
}

void arch_release_task_struct(struct task_struct *tsk)
{
	wasm_host_task_free(WASM_PTR(tsk));
}

void flush_thread(void)
{
}

void start_thread(struct pt_regs *regs, unsigned long pc, unsigned long sp)
{
	/* a tracer still asks for the number at the exit of execve() */
	s32 nr = regs->syscallno;

	memset(regs, 0, sizeof(*regs));
	regs->pc = pc;
	regs->sp = sp;
	regs->syscallno = nr;
}

void arch_cpu_idle(void)
{
	s64 ms = wasm_timer_sleep_ms();

#ifdef CONFIG_SMP
	if (!*wasm_pcpu()->pending && ms != 0)
#else
	if (!wasm_irq_pending && ms != 0)
#endif
		wasm_idle(ms);
	wasm_timer_poll(false);
	wasm_do_irqs();
}

void wasm_cpu_relax(void)
{
#ifdef CONFIG_SMP
	/* the CPU that this one waits for may wait for the host */
	if (!smp_processor_id() && READ_ONCE(wasm_host_calls))
		wasm_host_serve();
#endif
	/* a loop that waits for jiffies or for a device must see them move */
	if (!irqs_disabled()) {
		unsigned long flags;

		local_irq_save(flags);
		wasm_timer_poll(false);
		wasm_do_irqs();
		local_irq_restore(flags);
	}
}

#ifdef CONFIG_SMP
int wasm_nappers;

/* The CPU sleeps for 50 us, or until an unlock wakes it: only a word can */
void wasm_spin_nap(const volatile void *ptr, unsigned long val, int size)
{
	static int nobody;

	if (size != sizeof(int)) {
		ptr = &nobody;
		val = 0;
	}
	__atomic_fetch_add(&wasm_nappers, 1, __ATOMIC_SEQ_CST);
	__builtin_wasm_memory_atomic_wait32((int *)ptr, val, 50 * NSEC_PER_USEC);
	__atomic_fetch_sub(&wasm_nappers, 1, __ATOMIC_SEQ_CST);
}
#endif

unsigned long __get_wchan(struct task_struct *p)
{
	return 0;
}

void show_regs(struct pt_regs *regs)
{
	int i;

	show_regs_print_info(KERN_DEFAULT);
	pr_info("pc : %016llx lr : %016llx pstate: %08llx\n",
		regs->pc, regs->regs[30], regs->pstate);
	pr_info("sp : %016llx tpidr: %016llx\n", regs->sp, regs->cpu.tpidr);
	for (i = 0; i < 30; i += 3)
		pr_info("x%-2d: %016llx x%-2d: %016llx x%-2d: %016llx\n",
			i, regs->regs[i], i + 1, regs->regs[i + 1],
			i + 2, regs->regs[i + 2]);
}

void show_stack(struct task_struct *task, unsigned long *sp, const char *loglvl)
{
	/* the call stack is not in the memory; the host prints it at a trap */
}

void machine_restart(char *cmd)
{
	wasm_host_exit(2);
}

void machine_halt(void)
{
	wasm_host_exit(1);
}

void machine_power_off(void)
{
	wasm_host_exit(0);
}

void (*pm_power_off)(void);

static void wasm_power_off(void)
{
	wasm_host_exit(0);
}

static int __init wasm_power_off_init(void)
{
	return register_platform_power_off(wasm_power_off);
}
arch_initcall(wasm_power_off_init);

