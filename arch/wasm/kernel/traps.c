// SPDX-License-Identifier: GPL-2.0-only
/*
 * User mode. A task that runs a user program sits in wasm_user_loop(): it
 * gives its registers to the CPU emulator, lets it run user code for a
 * while and handles what made it stop: a system call, an exception or the
 * end of the slice.
 */

#include <linux/sched.h>
#include <linux/sched/signal.h>
#include <linux/sched/task_stack.h>
#include <linux/ptrace.h>
#include <linux/resume_user_mode.h>
#include <linux/signal.h>
#include <linux/syscalls.h>
#include <linux/uaccess.h>
#include <asm/host.h>
#include <asm/v86.h>
#include <asm/syscall.h>
#include <asm/traps.h>
#include <asm/unistd.h>

/* instructions of user code between two looks at the clock */
#define WASM_SLICE		100000
/* what a system call or a fault counts, so that many of them end a slice */
#define WASM_ENTRY_COST		500
/* the host gets a turn of its event loop this often while user code runs */
#define WASM_YIELD_NS		(5 * NSEC_PER_MSEC)

/*
 * The task whose segments, TLS descriptors and FPU state are in the
 * emulator. Its eflags are there too, pt_regs has them only after
 * wasm_get_flags(). The other registers are copied at every stop.
 */
static struct task_struct *cpu_owner;

/* set by the host when the JIT has modules to instantiate */
unsigned long wasm_jit_pending;
unsigned long wasm_elf_hwcap;

static const struct {
	u16 cwd, swd, twd, fop;
	u32 fip, fcs, foo, fos;
	u32 mxcsr, mxcsr_mask;
} fx_init __aligned(16) = { .cwd = 0x37f, .mxcsr = 0x1f80 };
static u8 fx_init_image[512] __aligned(16);

unsigned long wasm_get_flags(struct task_struct *task)
{
	struct pt_regs *regs = task_pt_regs(task);

	if (cpu_owner == task && !task->thread.flags_dirty)
		regs->flags = v86_get_eflags();
	return regs->flags;
}

void wasm_set_flags(struct task_struct *task, unsigned long flags)
{
	task_pt_regs(task)->flags = flags;
	task->thread.flags_dirty = true;
}

void wasm_cpu_save_fpu(struct task_struct *task)
{
	if (cpu_owner == task) {
		v86_user_fxsave(task->thread.fx);
		task->thread.fx_valid = true;
		wasm_get_flags(task);
	}
}

/* The state of @task in the emulator is not wanted anymore */
void wasm_cpu_drop(struct task_struct *task)
{
	if (cpu_owner == task) {
		wasm_get_flags(task);
		task->thread.flags_dirty = true;
		cpu_owner = NULL;
	}
}

/* The FPU state of @task was changed in task->thread.fx */
void wasm_cpu_reload_fpu(struct task_struct *task)
{
	wasm_cpu_drop(task);
}

static u32 tls_base(struct task_struct *task, u16 sel)
{
	unsigned int idx = sel >> 3;
	u64 d;

	if ((sel & 4) || idx < GDT_ENTRY_TLS_MIN || idx > GDT_ENTRY_TLS_MAX)
		return 0;
	d = task->thread.tls_array[idx - GDT_ENTRY_TLS_MIN];
	return (u32)(d >> 16 & 0xffffff) | (u32)(d >> 56) << 24;
}

static void load_segment(struct task_struct *task, int seg, u16 sel)
{
	v86_sreg[seg] = sel;
	v86_seg_is_null[seg] = !(sel & ~3);
	v86_seg_base[seg] = tls_base(task, sel);
}

/* set_thread_area() of @task: i386 loads the segments again on its way out */
void wasm_cpu_set_tls(struct task_struct *task, int idx)
{
	struct pt_regs *regs = task_pt_regs(task);

	if (cpu_owner != task)
		return;
	v86_gdt[idx] = task->thread.tls_array[idx - GDT_ENTRY_TLS_MIN];
	load_segment(task, V86_FS, regs->fs);
	load_segment(task, V86_GS, regs->gs);
	v86_update_state_flags();
}

static void cpu_load(struct task_struct *task, struct pt_regs *regs)
{
	u32 *r = v86_reg32;
	bool segs = false;

	if (unlikely(cpu_owner != task)) {
		struct task_struct *old = cpu_owner;
		int i;

		if (old) {
			v86_user_fxsave(old->thread.fx);
			old->thread.fx_valid = true;
			if (!old->thread.flags_dirty)
				task_pt_regs(old)->flags = v86_get_eflags();
		}
		if (task->thread.fx_valid)
			v86_user_fxrstor(task->thread.fx);
		else
			v86_user_fxrstor(fx_init_image);
		for (i = 0; i < GDT_ENTRY_TLS_ENTRIES; i++)
			v86_gdt[GDT_ENTRY_TLS_MIN + i] = task->thread.tls_array[i];
		cpu_owner = task;
		task->thread.flags_dirty = true;
		segs = true;
	}

	r[V86_EAX] = regs->ax;
	r[V86_ECX] = regs->cx;
	r[V86_EDX] = regs->dx;
	r[V86_EBX] = regs->bx;
	r[V86_ESP] = regs->sp;
	r[V86_EBP] = regs->bp;
	r[V86_ESI] = regs->si;
	r[V86_EDI] = regs->di;
	v86_eip = regs->ip;

	if (unlikely(task->thread.flags_dirty)) {
		v86_user_set_eflags(regs->flags);
		task->thread.flags_dirty = false;
	}
	if (unlikely(segs || regs->fs != v86_sreg[V86_FS] ||
		     regs->gs != v86_sreg[V86_GS])) {
		load_segment(task, V86_FS, regs->fs);
		load_segment(task, V86_GS, regs->gs);
		v86_update_state_flags();
	}
}

static inline void cpu_save(struct pt_regs *regs)
{
	const u32 *r = v86_reg32;

	regs->ax = r[V86_EAX];
	regs->cx = r[V86_ECX];
	regs->dx = r[V86_EDX];
	regs->bx = r[V86_EBX];
	regs->sp = r[V86_ESP];
	regs->bp = r[V86_EBP];
	regs->si = r[V86_ESI];
	regs->di = r[V86_EDI];
	regs->ip = v86_eip;
	regs->fs = v86_sreg[V86_FS];
	regs->gs = v86_sreg[V86_GS];
}

static void force_sig_trap(struct pt_regs *regs, int sig, int code, int vector,
			   unsigned long error)
{
	current->thread.trap_nr = vector;
	current->thread.error_code = error;
	if (code)
		force_sig_fault(sig, code, (void __user *)regs->ip);
	else
		force_sig(sig);
}

static void do_exception(struct pt_regs *regs, int vector)
{
	unsigned long error = v86_error_code;

	switch (vector) {
	case 14:
		do_page_fault(regs, error, v86_cr2);
		break;
	case 0:
		force_sig_trap(regs, SIGFPE, FPE_INTDIV, vector, error);
		break;
	case 1:
		force_sig_trap(regs, SIGTRAP, TRAP_BRKPT, vector, error);
		break;
	case 3:
		current->thread.trap_nr = vector;
		current->thread.error_code = error;
		force_sig_fault(SIGTRAP, TRAP_BRKPT, NULL);
		break;
	case 4:
	case 5:
		force_sig_trap(regs, SIGSEGV, 0, vector, error);
		break;
	case 6:
		force_sig_trap(regs, SIGILL, ILL_ILLOPN, vector, error);
		break;
	case 16:
	case 19:
		force_sig_trap(regs, SIGFPE, FPE_FLTINV, vector, error);
		break;
	case 17:
		force_sig_trap(regs, SIGBUS, BUS_ADRALN, vector, error);
		break;
	default:
		/* #GP and whatever else: no address, like x86 */
		force_sig_trap(regs, SIGSEGV, 0, vector, error);
		break;
	}
}

static void do_syscall(struct pt_regs *regs)
{
	unsigned long nr = regs->ax;

	regs->orig_ax = nr;
	regs->ax = -ENOSYS;
	if (likely(nr < NR_syscalls))
		regs->ax = sys_call_table[nr](regs);
}

/* The clock, the interrupts and the host: at the end of a slice */
static void slice_end(void)
{
	static u64 last_yield;
	u64 now;

	local_irq_disable();
	wasm_timer_poll();
	wasm_do_irqs();
	local_irq_enable();

	now = wasm_clock_ns();
	if (now - last_yield >= WASM_YIELD_NS) {
		wasm_host_yield();
		last_yield = wasm_clock_ns();
		local_irq_disable();
		wasm_do_irqs();
		local_irq_enable();
	}
}

void wasm_user_loop(void)
{
	struct pt_regs *regs = current_pt_regs();
	u32 slice_start = v86_icount;
	u32 used = WASM_SLICE;

	local_irq_enable();
	for (;;) {
		unsigned long flags;
		int ev;

		if (used >= WASM_SLICE) {
			slice_end();
			slice_start = v86_icount;
			used = 0;
		}

		while ((flags = read_thread_flags()) & _TIF_WORK_MASK) {
			if (flags & _TIF_NEED_RESCHED) {
				schedule();
				/* others ran: the slice starts again */
				slice_start = v86_icount;
				used = 0;
			}
			if (flags & (_TIF_SIGPENDING | _TIF_NOTIFY_SIGNAL))
				wasm_do_signal(regs);
			if (flags & _TIF_NOTIFY_RESUME)
				resume_user_mode_work(regs);
		}

		cpu_load(current, regs);
		ev = v86_user_run(WASM_SLICE - used);
		cpu_save(regs);
		if (unlikely(wasm_jit_pending)) {
			wasm_jit_pending = 0;
			wasm_host_jit();
		}
		used += v86_icount - slice_start + WASM_ENTRY_COST;
		slice_start = v86_icount;

		switch (ev & 0xff) {
		case V86_EVENT_INT80:
			do_syscall(regs);
			break;
		case V86_EVENT_EXCEPTION:
			regs->orig_ax = -1;
			do_exception(regs, ev >> 8);
			break;
		case V86_EVENT_SYSENTER:
			/* no vdso, so no program has a reason to use it */
			regs->orig_ax = -1;
			regs->ip -= 2;
			force_sig_trap(regs, SIGILL, ILL_ILLOPC, 6, 0);
			break;
		default:
			regs->orig_ax = -1;
			used = WASM_SLICE;
			break;
		}
	}
}

void __init wasm_cpu_init(void)
{
	memcpy(fx_init_image, &fx_init, sizeof(fx_init));
}
