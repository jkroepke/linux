// SPDX-License-Identifier: GPL-2.0-only

#include <linux/mm.h>
#include <linux/sched.h>
#include <linux/sched/signal.h>
#include <linux/signal.h>
#include <linux/perf_event.h>
#include <linux/uaccess.h>
#include <asm/traps.h>
#include <asm/a64_cpu.h>

static bool may_access(struct vm_area_struct *vma, unsigned int access)
{
	if (access == A64_WRITE)
		return vma->vm_flags & VM_WRITE;
	if (access == A64_EXEC)
		return vma->vm_flags & VM_EXEC;
	return vma->vm_flags & (VM_READ | VM_EXEC | VM_WRITE);
}

/*
 * Makes the page of @address present for @access (enum a64_access), as the fault
 * handler of a CPU would. Returns 0, or a signal with its code in @si_code.
 * @regs is NULL when the access is one of the kernel (mm/uaccess.c).
 */
int wasm_fault(unsigned long address, unsigned int access, struct pt_regs *regs,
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
	if (access == A64_WRITE)
		flags |= FAULT_FLAG_WRITE;
	else if (access == A64_EXEC)
		flags |= FAULT_FLAG_INSTRUCTION;

	perf_sw_event(PERF_COUNT_SW_PAGE_FAULTS, 1, regs, address);

	/* without the lock of the address space, that a thread on another CPU may hold */
	vma = IS_ENABLED(CONFIG_SMP) && regs ? lock_vma_under_rcu(mm, address) : NULL;
	if (vma) {
		if (unlikely(!may_access(vma, access))) {
			vma_end_read(vma);
			*si_code = SEGV_ACCERR;
			return SIGSEGV;
		}
		fault = handle_mm_fault(vma, address, flags | FAULT_FLAG_VMA_LOCK, regs);
		if (!(fault & (VM_FAULT_RETRY | VM_FAULT_COMPLETED)))
			vma_end_read(vma);
		if (!(fault & VM_FAULT_RETRY))
			goto done;
		if (fault & VM_FAULT_MAJOR)
			flags |= FAULT_FLAG_TRIED;
		if (fault_signal_pending(fault, regs)) {
			*si_code = 0;
			return 0;
		}
	}
retry:
	vma = lock_mm_and_find_vma(mm, address, regs);
	if (unlikely(!vma))
		return SIGSEGV;

	*si_code = SEGV_ACCERR;
	if (unlikely(!may_access(vma, access))) {
		mmap_read_unlock(mm);
		return SIGSEGV;
	}

	fault = handle_mm_fault(vma, address, flags, regs);

	/*
	 * Any signal ends an access of user code, which starts again, but only a
	 * fatal one an access of the kernel: that fails, and with it execve() or
	 * another system call. The kernel has no registers, which user_mode()
	 * would take for those of user code.
	 */
	if (fault_signal_pending(fault, regs ?: &wasm_kernel_regs)) {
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
done:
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
}
