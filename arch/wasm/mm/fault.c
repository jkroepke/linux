// SPDX-License-Identifier: GPL-2.0-only

#include <linux/mm.h>
#include <linux/sched.h>
#include <linux/sched/signal.h>
#include <linux/signal.h>
#include <linux/perf_event.h>
#include <linux/uaccess.h>
#include <asm/traps.h>
#include <asm/fault.h>

/*
 * Makes the page of @address present for a read or a write, as the fault
 * handler of a CPU would. Returns 0, or a signal with its code in @si_code.
 * @regs is NULL when the access is one of the kernel (mm/uaccess.c).
 */
int wasm_fault(unsigned long address, bool write, struct pt_regs *regs,
	       int *si_code)
{
	struct mm_struct *mm = current->mm;
	struct vm_area_struct *vma;
	unsigned int flags = FAULT_FLAG_DEFAULT;
	vm_fault_t fault;

	*si_code = SEGV_MAPERR;
	if (unlikely(!mm || address >= TASK_SIZE))
		return SIGSEGV;

	if (regs)
		flags |= FAULT_FLAG_USER;
	else
		/* a kernel access ends for a fatal signal only */
		flags &= ~FAULT_FLAG_INTERRUPTIBLE;
	if (write)
		flags |= FAULT_FLAG_WRITE;

	perf_sw_event(PERF_COUNT_SW_PAGE_FAULTS, 1, regs, address);
retry:
	vma = lock_mm_and_find_vma(mm, address, regs);
	if (unlikely(!vma))
		return SIGSEGV;

	*si_code = SEGV_ACCERR;
	if (write) {
		if (unlikely(!(vma->vm_flags & VM_WRITE)))
			goto bad_area;
	} else if (unlikely(!(vma->vm_flags & (VM_READ | VM_EXEC | VM_WRITE)))) {
		goto bad_area;
	}

	fault = handle_mm_fault(vma, address, flags, regs);

	if (fault_signal_pending(fault, regs)) {
		/* a signal is pending; a kernel access fails */
		*si_code = 0;
		return regs ? 0 : SIGKILL;
	}
	/* the fault is done and the lock is released */
	if (fault & VM_FAULT_COMPLETED)
		return 0;
	if (unlikely(fault & VM_FAULT_RETRY)) {
		flags |= FAULT_FLAG_TRIED;
		goto retry;
	}
	mmap_read_unlock(mm);

	if (likely(!(fault & VM_FAULT_ERROR)))
		return 0;
	if (fault & VM_FAULT_OOM) {
		if (!regs)
			return SIGKILL;
		pagefault_out_of_memory();
		*si_code = 0;
		return 0;
	}
	if (fault & (VM_FAULT_SIGBUS | VM_FAULT_HWPOISON | VM_FAULT_HWPOISON_LARGE)) {
		*si_code = BUS_ADRERR;
		return SIGBUS;
	}
	*si_code = SEGV_MAPERR;
	return SIGSEGV;

bad_area:
	mmap_read_unlock(mm);
	return SIGSEGV;
}

/* A page fault of user code: #PF of the CPU emulator */
void do_page_fault(struct pt_regs *regs, unsigned long error_code,
		   unsigned long address)
{
	int si_code;
	int sig;

	sig = wasm_fault(address, error_code & PF_WRITE, regs, &si_code);
	if (likely(!sig))
		return;

	current->thread.cr2 = address;
	current->thread.trap_nr = 14;
	current->thread.error_code = error_code | PF_USER;
	if (show_unhandled_signals && unhandled_signal(current, sig) &&
	    printk_ratelimit())
		pr_info("%s[%d]: segfault at %lx ip %08lx sp %08lx error %lx\n",
			current->comm, task_pid_nr(current), address, regs->ip,
			regs->sp, error_code);
	force_sig_fault(sig, si_code, (void __user *)address);
}
