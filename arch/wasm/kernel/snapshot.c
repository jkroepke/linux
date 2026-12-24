// SPDX-License-Identifier: GPL-2.0-only
/*
 * A snapshot of the running kernel.
 *
 * The host can save the memory, but not the stacks of the tasks: they are
 * stacks of the wasm engine. So the memory is saved at a point where no stack
 * matters. The task that asks for it is in a system call of its own that the
 * table does not have: it holds no lock and its frames are do_syscall() and
 * wasm_user_loop(). Every other task must be a kernel thread that sleeps in
 * the main loop of its function, where a second call of the function does
 * what a wake-up does: kthreadd, an idle worker of a workqueue, a rescuer,
 * the threads of smpboot, kswapd, the OOM reaper, khvcd.
 *
 * Before the memory is saved, these threads are made to look like new ones
 * that start in wasm_task_entry(), with their function as the first code.
 * What still points into the old stack of such a thread (an entry of a wait
 * queue, the timer of schedule_timeout()) must stay valid memory: the thread
 * gets a new stack and the old one is never freed. A wake-up through such an
 * entry wakes the right task once more than needed.
 *
 * The host ends the kernel that took the snapshot. A kernel that it starts
 * from the memory (the export wasm_resume) has a new CPU emulator, a clock
 * that goes on where the old one stopped, and the system call returns 1.
 */

#include <linux/capability.h>
#include <linux/cpu.h>
#include <linux/kthread.h>
#include <linux/random.h>
#include <linux/sched.h>
#include <linux/sched/signal.h>
#include <linux/sched/stat.h>
#include <linux/sched/task.h>
#include <linux/sched/task_stack.h>
#include <linux/slab.h>
#include <linux/timekeeping.h>
#include <asm/host.h>
#include <asm/mmu_context.h>
#include <asm/traps.h>

bool wasm_resume_pending;

unsigned long wasm_boot_stack(void);
unsigned long wasm_resume_stack(void);

/* the stack pointer of the task that goes on: its stack is empty */
unsigned long wasm_resume_stack(void)
{
	return (unsigned long)task_pt_regs(current) & ~15UL;
}

/* The first code of a kernel thread that lost its stack */
static int restart_kthread(void *unused)
{
	int (*fn)(void *) = kthread_func(current);

	current->thread.restarted = true;
	/*
	 * The idle task waits in rest_init() if it never ran, else in
	 * do_idle(): both go on with the idle loop.
	 */
	if (current == &init_task)
		cpu_startup_entry(CPUHP_ONLINE);
	/* kthreadd is no kthread of kthread.c */
	if (!fn)
		return kthreadd(NULL);
	kthread_exit(fn(kthread_data(current)));
}

static bool sleeps_in_its_loop(struct task_struct *t)
{
	if (!(t->flags & PF_KTHREAD) || task_is_running(t) || t->on_rq)
		return false;
	/* a worker that waits in the middle of a work item is not idle */
	if ((t->flags & PF_WQ_WORKER) && READ_ONCE(t->__state) != TASK_IDLE)
		return false;
	return true;
}

static int count_threads(void)
{
	struct task_struct *g, *t;
	int n = 0;

	rcu_read_lock();
	for_each_process_thread(g, t) {
		if (t == current)
			continue;
		if (!sleeps_in_its_loop(t)) {
			pr_info("snapshot: %s (%d) is in the way\n", t->comm, t->pid);
			n = -EBUSY;
			break;
		}
		n++;
	}
	rcu_read_unlock();
	return n;
}

long wasm_snapshot(struct pt_regs *regs)
{
	struct task_struct *g, *t;
	void **stacks;
	int i, n, m;

	if (!capable(CAP_SYS_BOOT))
		return -EPERM;
	if (!thread_group_empty(current))
		return -EBUSY;

	/* let the kernel threads end what they do */
	for (i = 0; i < 1000 && nr_running() > 1; i++)
		yield();
	n = count_threads();
	if (n < 0)
		return n;
	stacks = kcalloc(n, sizeof(*stacks), GFP_KERNEL);
	if (!stacks)
		return -ENOMEM;
	for (i = 0; i < n; i++) {
		stacks[i] = (void *)__get_free_pages(GFP_KERNEL | __GFP_ZERO,
						     THREAD_SIZE_ORDER);
		if (!stacks[i])
			goto nomem;
	}
	/* the allocations may have slept: nothing sleeps from here on */
	m = count_threads();
	if (m != n) {
		if (m >= 0)
			m = -EAGAIN;
		goto fail;
	}

	i = 0;
	for_each_process_thread(g, t) {
		if (t == current)
			continue;
		/* the old stack stays: wait queues and timers point into it */
		t->stack = stacks[i++];
		set_task_stack_end_magic(t);
		t->thread.sp = (unsigned long)task_pt_regs(t) & ~15UL;
		t->thread.kthread_fn = restart_kthread;
		t->thread.kthread_arg = NULL;
	}
	init_task.thread.sp = wasm_boot_stack();
	init_task.thread.kthread_fn = restart_kthread;
	kfree(stacks);

	regs->regs[0] = 1;
	wasm_resume_pending = true;
	wasm_host_snapshot();
	/* the host does not return: the threads of this kernel are gone */
	panic("the host returned from the snapshot");

nomem:
	m = -ENOMEM;
fail:
	for (i = 0; i < n; i++)
		free_pages((unsigned long)stacks[i], THREAD_SIZE_ORDER);
	kfree(stacks);
	return m;
}

/* In a kernel that the host started from the memory of a snapshot */
void wasm_resume_kernel(void)
{
	struct timespec64 now;
	u8 seed[32];

	wasm_resume_pending = false;
	wasm_cpu_setup();
	wasm_tlb_forget();
	/* every start from the snapshot has its own random numbers */
	wasm_host_random(WASM_PTR(seed), sizeof(seed));
	add_vmfork_randomness(seed, sizeof(seed));
	read_persistent_clock64(&now);
	do_settimeofday64(&now);
}
