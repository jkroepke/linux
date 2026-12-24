// SPDX-License-Identifier: GPL-2.0-only
/*
 * Signal frames of arm64, so that the libc of an arm64 program and its
 * unwinder find what they expect: struct rt_sigframe with the FPSIMD
 * record, and a frame record above it. After arch/arm64/kernel/signal.c.
 *
 * arm64 has no sa_restorer that every libc sets: a handler returns to
 * __kernel_rt_sigreturn of the vdso. Here it returns to a page of its own
 * with those two instructions, older than the vdso (kernel/vdso.c).
 */

#include <linux/sched.h>
#include <linux/sched/task_stack.h>
#include <linux/signal.h>
#include <linux/syscalls.h>
#include <linux/uaccess.h>
#include <linux/resume_user_mode.h>
#include <linux/ptrace.h>
#include <linux/binfmts.h>
#include <linux/mm.h>
#include <linux/elf.h>
#include <asm/host.h>
#include <asm/syscall.h>
#include <asm/traps.h>
#include <asm/ucontext.h>
#include <asm/unistd.h>
#include <asm/elf.h>

struct rt_sigframe {
	struct siginfo info;
	struct ucontext uc;
};

struct frame_record {
	u64 fp;
	u64 lr;
};

/* the records in uc_mcontext.__reserved, in this order */
struct sigframe_records {
	struct fpsimd_context fpsimd;
	struct esr_context esr;
	struct _aarch64_ctx end;
};

int show_unhandled_signals = 1;

/*
 * The page with the return of signal handlers
 */
static struct page *sigpage;

static const u32 sigreturn_code[] = {
	0xd2801168,	/* mov x8, #__NR_rt_sigreturn (139) */
	0xd4000001,	/* svc #0 */
};

static const struct vm_special_mapping sigpage_mapping = {
	.name = "[sigpage]",
	.pages = &sigpage,
};

static int __init sigpage_init(void)
{
	BUILD_BUG_ON(__NR_rt_sigreturn != 139);
	BUILD_BUG_ON(sizeof(struct rt_sigframe) + sizeof(struct frame_record) >
		     WASM_MINSIGSTKSZ);
	sigpage = alloc_page(GFP_KERNEL | __GFP_ZERO);
	if (!sigpage)
		return -ENOMEM;
	memcpy(page_address(sigpage), sigreturn_code, sizeof(sigreturn_code));
	wasm_vdso_init();
	return 0;
}
arch_initcall(sigpage_init);

int arch_setup_additional_pages(struct linux_binprm *bprm, int uses_interp)
{
	struct mm_struct *mm = current->mm;
	struct vm_area_struct *vma;
	unsigned long addr;
	int ret = 0;

	if (mmap_write_lock_killable(mm))
		return -EINTR;
	addr = get_unmapped_area(NULL, 0, PAGE_SIZE, 0, 0);
	if (IS_ERR_VALUE(addr)) {
		ret = addr;
		goto out;
	}
	vma = _install_special_mapping(mm, addr, PAGE_SIZE,
				       VM_READ | VM_EXEC | VM_MAYREAD |
				       VM_MAYWRITE | VM_MAYEXEC,
				       &sigpage_mapping);
	if (IS_ERR(vma))
		ret = PTR_ERR(vma);
	else
		mm->context.sigpage = addr;
	if (!ret) {
		addr = wasm_vdso_map(mm);
		if (IS_ERR_VALUE(addr))
			ret = addr;
		else
			mm->context.vdso = addr;
	}
out:
	mmap_write_unlock(mm);
	return ret;
}

static void fpsimd_to_user(struct fpsimd_context *ctx, const struct pt_regs *regs)
{
	ctx->head.magic = FPSIMD_MAGIC;
	ctx->head.size = sizeof(*ctx);
	ctx->fpsr = regs->cpu.fpsr;
	ctx->fpcr = regs->cpu.fpcr;
	memcpy(ctx->vregs, regs->cpu.v, sizeof(ctx->vregs));
}

static int restore_sigframe(struct pt_regs *regs, struct rt_sigframe __user *sf)
{
	struct sigcontext __user *sc = &sf->uc.uc_mcontext;
	char __user *base = (char __user *)sc->__reserved;
	struct fpsimd_context fpsimd;
	bool have_fpsimd = false;
	size_t offset = 0;
	sigset_t set;
	int err;

	err = __copy_from_user(&set, &sf->uc.uc_sigmask, sizeof(set));
	if (err)
		return -EFAULT;
	set_current_blocked(&set);

	if (__copy_from_user(regs->regs, sc->regs, sizeof(regs->regs)) ||
	    __get_user(regs->sp, &sc->sp) ||
	    __get_user(regs->pc, &sc->pc) ||
	    __get_user(regs->pstate, &sc->pstate))
		return -EFAULT;
	regs->pstate &= PSR_USER_MASK;

	/* the system call of the interrupted code is not restarted */
	forget_syscall(regs);

	for (;;) {
		struct _aarch64_ctx head;

		if (offset + sizeof(head) > sizeof(sc->__reserved))
			return -EINVAL;
		if (__copy_from_user(&head, base + offset, sizeof(head)))
			return -EFAULT;
		if (!head.magic)
			break;
		if (head.size < sizeof(head) || (head.size & 15) ||
		    head.size > sizeof(sc->__reserved) - offset)
			return -EINVAL;
		if (head.magic == FPSIMD_MAGIC) {
			if (have_fpsimd || head.size != sizeof(fpsimd))
				return -EINVAL;
			if (__copy_from_user(&fpsimd, base + offset, sizeof(fpsimd)))
				return -EFAULT;
			have_fpsimd = true;
		}
		/* other records (ESR, ...) carry nothing to restore */
		offset += head.size;
	}
	if (!have_fpsimd)
		return -EINVAL;

	regs->cpu.fpsr = fpsimd.fpsr;
	regs->cpu.fpcr = fpsimd.fpcr;
	memcpy(regs->cpu.v, fpsimd.vregs, sizeof(regs->cpu.v));
	return 0;
}

SYSCALL_DEFINE0(rt_sigreturn)
{
	struct pt_regs *regs = current_pt_regs();
	struct rt_sigframe __user *frame;

	/* Always make any pending restarted system calls return -EINTR */
	current->restart_block.fn = do_no_restart_syscall;

	if (regs->sp & 15)
		goto badframe;
	frame = (struct rt_sigframe __user *)regs->sp;
	if (!access_ok(frame, sizeof(*frame)))
		goto badframe;
	if (restore_sigframe(regs, frame))
		goto badframe;
	if (restore_altstack(&frame->uc.uc_stack))
		goto badframe;
	return regs->regs[0];

badframe:
	if (show_unhandled_signals && printk_ratelimit())
		pr_info("%s[%d]: bad frame in rt_sigreturn: pc=%016llx sp=%016llx\n",
			current->comm, task_pid_nr(current), regs->pc, regs->sp);
	force_sig(SIGSEGV);
	return 0;
}

static int setup_rt_frame(struct ksignal *ksig, sigset_t *set, struct pt_regs *regs)
{
	struct rt_sigframe __user *frame;
	struct frame_record __user *next;
	struct frame_record record;
	struct sigframe_records rec = { };
	struct sigcontext __user *sc;
	unsigned long sp;
	size_t reclen;
	int err = 0;

	sp = sigsp(regs->sp, ksig);
	sp = round_down(sp - sizeof(struct frame_record), 16);
	next = (struct frame_record __user *)sp;
	sp = round_down(sp, 16) - round_up(sizeof(*frame), 16);
	frame = (struct rt_sigframe __user *)sp;
	if (!access_ok(frame, sp - (unsigned long)frame +
		       sizeof(*frame) + sizeof(*next) + 16))
		return -EFAULT;

	err |= __put_user(0, &frame->uc.uc_flags);
	err |= __put_user(NULL, &frame->uc.uc_link);
	err |= __save_altstack(&frame->uc.uc_stack, regs->sp);

	/* the frame record, so that an unwinder gets past the handler */
	record.fp = regs->regs[29];
	record.lr = regs->regs[30];
	err |= __copy_to_user(next, &record, sizeof(record));

	sc = &frame->uc.uc_mcontext;
	err |= __copy_to_user(sc->regs, regs->regs, sizeof(regs->regs));
	err |= __put_user(regs->sp, &sc->sp);
	err |= __put_user(regs->pc, &sc->pc);
	err |= __put_user(regs->pstate, &sc->pstate);
	err |= __put_user(current->thread.fault_address, &sc->fault_address);
	err |= __copy_to_user(&frame->uc.uc_sigmask, set, sizeof(*set));

	fpsimd_to_user(&rec.fpsimd, regs);
	if (current->thread.fault_code) {
		rec.esr.head.magic = ESR_MAGIC;
		rec.esr.head.size = sizeof(rec.esr);
		rec.esr.esr = current->thread.fault_code;
		reclen = sizeof(rec);
	} else {
		/* the terminator, where the ESR record would be */
		reclen = sizeof(rec.fpsimd) + sizeof(rec.end);
	}
	err |= __copy_to_user(sc->__reserved, &rec, reclen);

	if (ksig->ka.sa.sa_flags & SA_SIGINFO) {
		err |= copy_siginfo_to_user(&frame->info, &ksig->info);
		regs->regs[1] = (unsigned long)&frame->info;
		regs->regs[2] = (unsigned long)&frame->uc;
	}
	if (err)
		return -EFAULT;

	regs->regs[0] = ksig->sig;
	regs->sp = (unsigned long)frame;
	regs->regs[29] = (unsigned long)&next->fp;
	regs->pc = (unsigned long)ksig->ka.sa.sa_handler;
	if (ksig->ka.sa.sa_flags & SA_RESTORER)
		regs->regs[30] = (unsigned long)ksig->ka.sa.sa_restorer;
	else
		regs->regs[30] = current->mm->context.sigpage;
	return 0;
}

static void handle_signal(struct ksignal *ksig, struct pt_regs *regs)
{
	sigset_t *oldset = sigmask_to_save();
	int failed;

	failed = setup_rt_frame(ksig, oldset, regs) < 0;
	signal_setup_done(failed, ksig, test_thread_flag(TIF_SINGLESTEP));
}

void wasm_do_signal(struct pt_regs *regs)
{
	unsigned long continue_addr = 0, restart_addr = 0;
	bool syscall = in_syscall(regs);
	struct ksignal ksig;
	int retval = 0;

	/*
	 * If we were from a system call, check for system call restarting,
	 * as arch/arm64 does: set up for a restart first, undo it if a
	 * handler runs that does not want it.
	 */
	if (syscall) {
		continue_addr = regs->pc;
		restart_addr = continue_addr - 4;
		retval = regs->regs[0];

		/* avoid additional syscall restarting via ret_to_user */
		forget_syscall(regs);

		switch (retval) {
		case -ERESTARTNOHAND:
		case -ERESTARTSYS:
		case -ERESTARTNOINTR:
		case -ERESTART_RESTARTBLOCK:
			regs->regs[0] = regs->orig_x0;
			regs->pc = restart_addr;
			break;
		}
	}

	if (get_signal(&ksig)) {
		if (regs->pc == restart_addr &&
		    (retval == -ERESTARTNOHAND ||
		     retval == -ERESTART_RESTARTBLOCK ||
		     (retval == -ERESTARTSYS &&
		      !(ksig.ka.sa.sa_flags & SA_RESTART)))) {
			regs->regs[0] = -EINTR;
			regs->pc = continue_addr;
		}
		handle_signal(&ksig, regs);
		return;
	}

	/* no handler: restart_syscall() for the calls that need it */
	if (syscall && regs->pc == restart_addr) {
		if (retval == -ERESTART_RESTARTBLOCK)
			regs->regs[8] = __NR_restart_syscall;
	}

	restore_saved_sigmask();
}
