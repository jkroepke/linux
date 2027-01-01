// SPDX-License-Identifier: GPL-2.0-only
/*
 * User mode. A task that runs a user program sits in wasm_user_loop(): it
 * lets the CPU emulator run user code on its registers for a while and
 * handles what made it stop: a system call, an exception or the end of the
 * slice.
 */

#include <linux/mm.h>
#include <linux/oom.h>
#include <linux/sched.h>
#include <linux/sched/signal.h>
#include <linux/sched/task_stack.h>
#include <linux/percpu.h>
#include <linux/ptrace.h>
#include <linux/resume_user_mode.h>
#include <linux/seccomp.h>
#include <linux/signal.h>
#include <linux/smp.h>
#include <linux/swap.h>
#include <linux/syscalls.h>
#include <linux/tick.h>
#include <linux/uaccess.h>
#include <asm/cpu.h>
#include <asm/host.h>
#include <asm/mmu_context.h>
#include <asm/quiet.h>
#include <asm/syscall.h>
#include <asm/traps.h>
#include <asm/unistd.h>

/* instructions of user code between two looks at the clock */
#define WASM_SLICE		100000
/* what a system call or a fault counts, so that many of them end a slice */
#define WASM_ENTRY_COST		500
/* the host gets a turn of its event loop this often */
#define WASM_YIELD_NS		(5 * NSEC_PER_MSEC)
/* or this often while another task waits for an answer of it */
#define WASM_OWED_NS		(500 * NSEC_PER_USEC)
/*
 * Some calls take milliseconds, and WASM_ENTRY_COST does not know that. So the
 * clock is looked at after so many calls and faults, and sooner after it said
 * that the slice took too long. Each look costs as much as an empty call.
 */
#define WASM_CLOCK_CALLS	64

#ifndef CONFIG_SMP
struct a64_info *wasm_cpu_info;
#endif
unsigned long wasm_elf_hwcap, wasm_elf_hwcap2;

/* ESR_ELx of arm64, for the signal frame: what a handler may look at */
#define ESR_EC_IABT_LOW		(0x20UL << 26)
#define ESR_EC_DABT_LOW		(0x24UL << 26)
#define ESR_EC_PC_ALIGN		(0x22UL << 26)
#define ESR_EC_BRK64		(0x3cUL << 26)
#define ESR_IL			(1UL << 25)
#define ESR_WNR			(1UL << 6)
#define ESR_FSC_FAULT_L3	0x07
#define ESR_FSC_PERM_L3		0x0f

/*
 * An instruction needs a few pages at the same time: its own, and those that it
 * reads and writes. Without free memory, reclaim may take one of them for the
 * next one, forever: it finds a page each time, so nobody calls the OOM killer.
 * So many faults without a single instruction in between are that.
 */
#define WASM_STUCK		1000

static void force_fault(int sig, int code, unsigned long addr, unsigned long esr)
{
	current->thread.fault_address = addr;
	current->thread.fault_code = esr;
	force_sig_fault(sig, code, (void __user *)addr);
}

static void do_fault(struct pt_regs *regs)
{
	unsigned long addr = wasm_cpu_info->addr;
	unsigned int access = wasm_cpu_info->access;
	unsigned long esr;
	int si_code, sig;

	sig = wasm_fault(addr, access, regs, &si_code);
	if (likely(!sig))
		return;

	esr = (access == A64_EXEC ? ESR_EC_IABT_LOW : ESR_EC_DABT_LOW) | ESR_IL;
	if (access == A64_WRITE)
		esr |= ESR_WNR;
	esr |= si_code == SEGV_ACCERR ? ESR_FSC_PERM_L3 : ESR_FSC_FAULT_L3;

	if (show_unhandled_signals && unhandled_signal(current, sig) &&
	    printk_ratelimit())
		pr_info("%s[%d]: unhandled fault at %016lx, pc %016llx sp %016llx, access %u\n",
			current->comm, task_pid_nr(current), addr, regs->pc,
			regs->sp, access);
	force_fault(sig, si_code, addr, esr);
}

static void do_stuck(void)
{
	struct oom_control oc = {
		.gfp_mask = GFP_HIGHUSER_MOVABLE,
	};

	/* a cgroup of a node at its own limit: no other one shall pay for it */
	if (global_zone_page_state(NR_FREE_PAGES) + ram_on_demand_left() >
	    2 * totalreserve_pages)
		return;
	if (!mutex_trylock(&oom_lock))
		return;
	out_of_memory(&oc);
	mutex_unlock(&oom_lock);
	current->thread.stuck = 0;
}

static void do_undef(struct pt_regs *regs)
{
	if (show_unhandled_signals && unhandled_signal(current, SIGILL) &&
	    printk_ratelimit())
		pr_info("%s[%d]: undefined instruction %08x at pc %016llx\n",
			current->comm, task_pid_nr(current),
			wasm_cpu_info->insn, regs->pc);
	force_fault(SIGILL, ILL_ILLOPC, regs->pc, 0);
}

/* a tracer tells entry from exit by x7, as on arm64 */
static void syscall_trace_exit(struct pt_regs *regs)
{
	/* of now: a tracer may have come during the call, at an event for example */
	unsigned long flags = read_thread_flags();

	if (flags & _TIF_SYSCALL_TRACE) {
		u64 x7 = regs->regs[7];

		regs->regs[7] = 1;
		ptrace_report_syscall_exit(regs, 0);
		regs->regs[7] = x7;
	} else if (flags & _TIF_SINGLESTEP) {
		/* the step ends before the next instruction */
		force_sig_fault(SIGTRAP, TRAP_TRACE, (void __user *)regs->pc);
	}
}

static void do_syscall(struct pt_regs *regs)
{
	unsigned long nr = (u32)regs->regs[8];
	unsigned long flags = read_thread_flags();

	regs->orig_x0 = regs->regs[0];
	regs->syscallno = nr;

	/* not in the table: the task must hold nothing when the memory is saved */
	if (IS_ENABLED(CONFIG_WASM_SNAPSHOT) && unlikely(nr == __NR_wasm_snapshot)) {
		regs->regs[0] = wasm_snapshot(regs);
		return;
	}

	if (unlikely(flags & _TIF_SYSCALL_WORK)) {
		/*
		 * A tracer sees the first argument in x0 and may change it, or
		 * the call, or skip it: then x0 is the result. As on arm64, only
		 * syscall(-1) of the program itself has one already.
		 */
		if (regs->syscallno == NO_SYSCALL)
			regs->regs[0] = -ENOSYS;
		if (flags & (_TIF_SYSCALL_TRACE | _TIF_SYSCALL_EMU)) {
			u64 x7 = regs->regs[7];
			bool ok;

			regs->regs[7] = 0;
			ok = ptrace_report_syscall_permit_entry(regs);
			regs->regs[7] = x7;
			if (!ok) {
				forget_syscall(regs);
				goto trace_exit;
			}
			/* the tracer does the call itself */
			if (flags & _TIF_SYSCALL_EMU)
				goto trace_exit;
		}
		if (!seccomp_permit_syscall())
			goto trace_exit;
		nr = regs->syscallno;
		if (nr == NO_SYSCALL)
			goto trace_exit;
	}

	if (likely(nr < NR_syscalls))
		regs->regs[0] = sys_call_table[nr](regs);
	else
		regs->regs[0] = -ENOSYS;

trace_exit:
	syscall_trace_exit(regs);
}

#ifdef CONFIG_SMP
#define last_yield	(wasm_pcpu()->last_yield)
#else
static u64 last_yield;
#endif

/*
 * How many answers of the host the kernel waits for, and the task that asked
 * last. They need a turn of the host: a program that keeps the CPU busy gives it
 * one sooner then. Not the one that asked: it asks for more, or it sleeps.
 */
atomic_t wasm_host_owes = ATOMIC_INIT(0);
struct task_struct *wasm_host_asker;

/* The host gets a turn if its last one was long ago */
static void host_turn(void)
{
	u64 wait = WASM_YIELD_NS;

	if (atomic_read(&wasm_host_owes) && READ_ONCE(wasm_host_asker) != current)
		wait = WASM_OWED_NS;
	if (wasm_clock_ns() - last_yield < wait)
		return;
	wasm_host_yield();
	last_yield = wasm_clock_ns();
	local_irq_disable();
	wasm_do_irqs();
	local_irq_enable();
}

static DEFINE_PER_CPU(bool, slept_long);

/*
 * Sleeps until an interrupt. This is a turn of the host, too: a program that
 * goes on must not wait for another one. If it was short, an interrupt may have
 * come before, and the host had none.
 */
void wasm_idle(s64 ms)
{
	u64 start = wasm_clock_ns(), now;

	wasm_rests(start);
	wasm_host_idle(ms);
	now = wasm_clock_ns();
	wasm_rested(start, now);
	if (now - start >= 100 * NSEC_PER_USEC)
		last_yield = now;
	__this_cpu_write(slept_long, now - start >= NSEC_PER_MSEC);
}

/*
 * The idle loop lets the tick run for one more time before it stops it, in case
 * that there is work again soon. Here this tick wakes a thread of the host. So not
 * if the last sleep was a long one: the next one may be, too.
 */
void arch_cpu_idle_enter(void)
{
	if (__this_cpu_read(slept_long))
		tick_nohz_idle_stop_tick();
}

/* cond_resched() of a long call (asm/irqflags.h) */
void wasm_cond_poll(void)
{
	wasm_cond_count = 0;
	if (irqs_disabled())
		return;
	wasm_irq_poll();
	if (!preempt_count() && system_state == SYSTEM_RUNNING)
		host_turn();
}

/* The clock, the interrupts and the host: at the end of a slice */
static void slice_end(void)
{
	local_irq_disable();
	wasm_timer_poll(true);
	wasm_do_irqs();
	local_irq_enable();
	host_turn();
}

/* schedule() of a task that runs user code: another CPU may go on with it */
static void schedule_user(void)
{
#ifdef CONFIG_SMP
	/* nothing of the task is on this stack */
	current->thread.kthread_fn = NULL;
	WRITE_ONCE(current->thread.movable, true);
	schedule();
	WRITE_ONCE(current->thread.movable, false);
#else
	schedule();
#endif
}

#ifdef CONFIG_SMP
static DEFINE_PER_CPU_ALIGNED(call_single_data_t, move_csd);

static void wake_here(void *task)
{
	wake_up_state(task, TASK_PARKED);
}

/*
 * The task sleeps until @cpu wakes it, and goes on there: with @fn if it is a
 * kernel thread. It may come back here without a move, and -1 is none.
 */
static void go_to(int cpu, int (*fn)(void *), void *arg)
{
	call_single_data_t *csd = this_cpu_ptr(&move_csd);

	if (cpu < 0 || READ_ONCE(csd->node.u_flags) & CSD_FLAG_LOCK)
		return;		/* the one before is still on its way */
	INIT_CSD(csd, wake_here, current);
	current->wake_cpu = cpu;
	/* nobody else wakes it, and it leaves the queue here at once */
	set_special_state(TASK_PARKED);
	smp_call_function_single_async(cpu, csd);
	current->thread.kthread_fn = fn;
	current->thread.kthread_arg = arg;
	WRITE_ONCE(current->thread.movable, true);
	schedule();
	WRITE_ONCE(current->thread.movable, false);
	current->thread.kthread_fn = NULL;
}

/*
 * After a change of its CPUs a task stays where its stack is
 * (affine_move_task()): it leaves by itself, before it returns to user code,
 * or a kernel thread where it can go on with @fn.
 */
void wasm_leave_cpu(int (*fn)(void *), void *arg)
{
	int cpu;

	while (!cpumask_test_cpu(smp_processor_id(), current->cpus_ptr)) {
		cpu = cpumask_any_and(cpu_active_mask, current->cpus_ptr);
		if (cpu >= nr_cpu_ids)
			break;
		go_to(cpu, fn, arg);
		cpu_relax();
	}
}
#endif

void wasm_user_loop(void)
{
	struct pt_regs *regs = current_pt_regs();
	struct a64_info *info = wasm_cpu_info;
	u64 slice_start = info->icount;
	u32 used = WASM_SLICE, calls = 0, look = 1;
	u64 began = 0;

	local_irq_enable();
	for (;;) {
		unsigned long flags;
		u32 ran;
		int ev;

		if (used >= WASM_SLICE) {
			slice_end();
#ifdef CONFIG_SMP
			wasm_look();
			go_to(wasm_spread(), NULL, NULL);
#endif
			slice_start = info->icount;
			used = 0;
			began = wasm_clock_ns();
		}

		while ((flags = read_thread_flags()) & _TIF_WORK_MASK) {
			if (flags & _TIF_NEED_RESCHED) {
				schedule_user();
				/* tasks that take turns may not end a slice for long */
				host_turn();
				/* others ran: the slice starts again, but not its time */
				slice_start = info->icount;
				used = 0;
			}
			if (flags & (_TIF_SIGPENDING | _TIF_NOTIFY_SIGNAL))
				wasm_do_signal(regs);
			if (flags & _TIF_NOTIFY_RESUME) {
				resume_user_mode_work(regs);
#ifdef CONFIG_SMP
				wasm_leave_cpu(NULL, NULL);
#endif
			}
		}
		/* user code is not in a system call */
		regs->syscallno = NO_SYSCALL;

		wasm_mm_load(current->mm);
		ev = a64_run(WASM_PTR(regs), WASM_SLICE - used,
			     unlikely(flags & _TIF_SINGLESTEP) ? A64_RUN_STEP : 0);
		ran = info->icount - slice_start;
		used += ran + WASM_ENTRY_COST;
		slice_start = info->icount;
		if (ran || ev != A64_EV_FAULT)
			current->thread.stuck = 0;

		switch (ev) {
		case A64_EV_SYSCALL:
			do_syscall(regs);
#ifdef CONFIG_SMP
			go_to(wasm_gather(), NULL, NULL);
#endif
			break;
		case A64_EV_FAULT:
			do_fault(regs);
			if (unlikely(++current->thread.stuck > WASM_STUCK))
				do_stuck();
			break;
		case A64_EV_UNDEF:
			do_undef(regs);
			break;
		case A64_EV_BRK:
			force_fault(SIGTRAP, TRAP_BRKPT, regs->pc,
				    ESR_EC_BRK64 | ESR_IL |
				    ((info->insn >> 5) & 0xffff));
			break;
		case A64_EV_ALIGN:
			force_fault(SIGBUS, BUS_ADRALN, info->addr,
				    ESR_EC_PC_ALIGN | ESR_IL);
			break;
		case A64_EV_STEP:
			if (flags & _TIF_SINGLESTEP)
				force_sig_fault(SIGTRAP, TRAP_TRACE,
						(void __user *)regs->pc);
			break;
		default:
			/* the budget is used up, or the host wants a look */
			used = WASM_SLICE;
			break;
		}
		if (++calls >= look) {
			calls = 0;
			look = min(look * 2, WASM_CLOCK_CALLS);
			if (wasm_clock_ns() - began >= WASM_YIELD_NS) {
				used = WASM_SLICE;
				look = 1;
			}
		}
	}
}

/* also for a CPU emulator that is new under a kernel that is not */
void wasm_cpu_setup(void)
{
	int abi = a64_init();

	if (abi != A64_ABI)
		panic("the CPU emulator has ABI %d, the kernel %d", abi, A64_ABI);
	wasm_cpu_info = (struct a64_info *)(unsigned long)a64_info();
}

void __init wasm_cpu_init(void)
{
	wasm_cpu_setup();
	/* with HWCAP_CPUID the CPU emulates the reads of the ID registers */
	wasm_elf_hwcap = wasm_cpu_info->hwcap;
	wasm_elf_hwcap2 = wasm_cpu_info->hwcap2;
}
