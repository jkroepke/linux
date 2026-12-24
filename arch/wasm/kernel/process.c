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
#include <asm/v86.h>
#include <asm/switch_to.h>
#include <asm/processor.h>

struct task_struct *wasm_current = &init_task;
static struct task_struct *wasm_last_task;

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
	return next->thread.sp;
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

	schedule_tail(wasm_last_task);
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
	regs->ax = 0;
	if (args->stack)
		regs->sp = args->stack;

	if (args->flags & CLONE_SETTLS) {
		extern int wasm_set_thread_area(struct task_struct *p,
						void __user *u_info, int can_allocate);
		return wasm_set_thread_area(p, (void __user *)args->tls, 0);
	}
	return 0;
}

int arch_dup_task_struct(struct task_struct *dst, struct task_struct *src)
{
	/* the child starts with the FPU state of the parent */
	wasm_cpu_save_fpu(src);
	*dst = *src;
	return 0;
}

void arch_release_task_struct(struct task_struct *tsk)
{
	wasm_cpu_drop(tsk);
	wasm_host_task_free(tsk);
}

void flush_thread(void)
{
	struct thread_struct *t = &current->thread;

	wasm_cpu_drop(current);
	memset(t->tls_array, 0, sizeof(t->tls_array));
	t->fsbase = 0;
	t->gsbase = 0;
	t->fx_valid = false;
}

void start_thread(struct pt_regs *regs, unsigned long ip, unsigned long sp)
{
	regs->fs = 0;
	regs->gs = 0;
	regs->ds = __USER_DS;
	regs->es = __USER_DS;
	regs->ss = __USER_DS;
	regs->cs = __USER_CS;
	regs->ip = ip;
	regs->sp = sp;
	regs->flags = 0x200;
	regs->orig_ax = -1;
	wasm_cpu_drop(current);
}

void arch_cpu_idle(void)
{
	s64 ms = wasm_timer_sleep_ms();

	if (!wasm_irq_pending && ms != 0)
		wasm_host_idle(ms);
	wasm_timer_poll();
	wasm_do_irqs();
}

void wasm_cpu_relax(void)
{
	/* a loop that waits for jiffies or for a device must see them move */
	if (!irqs_disabled()) {
		unsigned long flags;

		local_irq_save(flags);
		wasm_timer_poll();
		wasm_do_irqs();
		local_irq_restore(flags);
	}
}

unsigned long __get_wchan(struct task_struct *p)
{
	return 0;
}

void show_regs(struct pt_regs *regs)
{
	show_regs_print_info(KERN_DEFAULT);
	pr_info("EIP: %08lx EFLAGS: %08lx ORIG_EAX: %08lx\n",
		regs->ip, regs->flags, regs->orig_ax);
	pr_info("EAX: %08lx EBX: %08lx ECX: %08lx EDX: %08lx\n",
		regs->ax, regs->bx, regs->cx, regs->dx);
	pr_info("ESI: %08lx EDI: %08lx EBP: %08lx ESP: %08lx\n",
		regs->si, regs->di, regs->bp, regs->sp);
	pr_info("DS: %04x ES: %04x FS: %04x GS: %04x SS: %04x\n",
		regs->ds, regs->es, regs->fs, regs->gs, regs->ss);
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

