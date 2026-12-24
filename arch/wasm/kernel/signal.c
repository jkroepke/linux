// SPDX-License-Identifier: GPL-2.0-only
/*
 * Signal frames of i386, so that the libc of an i386 program and its
 * unwinder find what they expect. After arch/x86/kernel/signal_32.c,
 * signal.c and fpu/regset.c.
 */

#include <linux/sched.h>
#include <linux/sched/task_stack.h>
#include <linux/signal.h>
#include <linux/syscalls.h>
#include <linux/uaccess.h>
#include <linux/resume_user_mode.h>
#include <linux/ptrace.h>
#include <asm/host.h>
#include <asm/syscall.h>
#include <asm/traps.h>
#include <asm/ucontext.h>
#include <asm/unistd.h>

#define X86_EFLAGS_CF	0x00000001
#define X86_EFLAGS_PF	0x00000004
#define X86_EFLAGS_AF	0x00000010
#define X86_EFLAGS_ZF	0x00000040
#define X86_EFLAGS_SF	0x00000080
#define X86_EFLAGS_TF	0x00000100
#define X86_EFLAGS_DF	0x00000400
#define X86_EFLAGS_OF	0x00000800
#define X86_EFLAGS_RF	0x00010000
#define X86_EFLAGS_AC	0x00040000

#define FIX_EFLAGS	(X86_EFLAGS_AC | X86_EFLAGS_OF | X86_EFLAGS_DF | \
			 X86_EFLAGS_TF | X86_EFLAGS_SF | X86_EFLAGS_ZF | \
			 X86_EFLAGS_AF | X86_EFLAGS_PF | X86_EFLAGS_CF | \
			 X86_EFLAGS_RF)

struct sigframe {
	u32 pretcode;
	int sig;
	struct sigcontext sc;
	struct _fpstate fpstate_unused;
	unsigned int extramask[1];
	char retcode[8];
	/* fp state follows here */
};

struct rt_sigframe {
	u32 pretcode;
	int sig;
	u32 pinfo;
	u32 puc;
	struct siginfo info;
	struct ucontext uc;
	char retcode[8];
	/* fp state follows here */
};

/* The FXSAVE image as the kernel keeps it */
struct fxregs {
	u16 cwd, swd, twd, fop;
	u32 fip, fcs, foo, fos;
	u32 mxcsr, mxcsr_mask;
	u32 st_space[32];
	u32 xmm_space[64];
	u32 padding[12 + 12];
};

/* The FSAVE image: what the first 112 bytes of struct _fpstate hold */
struct fregs {
	u32 cwd, swd, twd, fip, fcs, foo, fos;
	u8 st_space[80];
	u32 status;
};

#define FPREG_ADDR(f, n)	((struct _fpxreg *)((void *)(f)->st_space + (n) * 16))

int show_unhandled_signals = 1;

static u32 twd_fxsr_to_i387(const struct fxregs *fxsave)
{
	u32 tos = (fxsave->swd >> 11) & 7;
	u32 twd = fxsave->twd;
	u32 ret = 0xffff0000u;
	u32 tag;
	int i;

	for (i = 0; i < 8; i++, twd >>= 1) {
		if (twd & 1) {
			const struct _fpxreg *st = FPREG_ADDR(fxsave, (i - tos) & 7);

			switch (st->exponent & 0x7fff) {
			case 0x7fff:
				tag = 2;
				break;
			case 0x0000:
				if (!st->significand[0] && !st->significand[1] &&
				    !st->significand[2] && !st->significand[3])
					tag = 1;
				else
					tag = 2;
				break;
			default:
				tag = (st->significand[3] & 0x8000) ? 0 : 2;
				break;
			}
		} else {
			tag = 3;
		}
		ret |= tag << (2 * i);
	}
	return ret;
}

static u16 twd_i387_to_fxsr(u16 twd)
{
	unsigned int tmp = ~twd;

	tmp = (tmp | (tmp >> 1)) & 0x5555;
	tmp = (tmp | (tmp >> 1)) & 0x3333;
	tmp = (tmp | (tmp >> 2)) & 0x0f0f;
	tmp = (tmp | (tmp >> 4)) & 0x00ff;
	return tmp;
}

static int save_fpstate(void __user *buf)
{
	struct fxregs *fx = (struct fxregs *)current->thread.fx;
	struct fregs env;
	int i;

	wasm_cpu_save_fpu(current);
	if (!current->thread.fx_valid) {
		memset(fx, 0, sizeof(*fx));
		fx->cwd = 0x37f;
		fx->mxcsr = 0x1f80;
		current->thread.fx_valid = true;
	}

	env.cwd = fx->cwd | 0xffff0000u;
	env.swd = fx->swd | 0xffff0000u;
	env.twd = twd_fxsr_to_i387(fx);
	env.fip = fx->fip;
	env.fcs = (u16)fx->fcs | ((u32)fx->fop << 16);
	env.foo = fx->foo;
	env.fos = fx->fos;
	for (i = 0; i < 8; i++)
		memcpy(env.st_space + i * 10, FPREG_ADDR(fx, i), 10);
	/* status and magic: FXSR data follows */
	env.status = fx->swd | X86_FXSR_MAGIC << 16;

	if (copy_to_user(buf, &env, sizeof(env)) ||
	    copy_to_user(buf + sizeof(env), fx, sizeof(*fx)))
		return -EFAULT;
	return 0;
}

static int restore_fpstate(void __user *buf)
{
	struct fxregs *fx = (struct fxregs *)current->thread.fx;
	struct fxregs new;
	struct fregs env;
	int i;

	if (!buf) {
		/* no FPU state in the frame: start again */
		current->thread.fx_valid = false;
		wasm_cpu_reload_fpu(current);
		return 0;
	}
	if (copy_from_user(&env, buf, sizeof(env)) ||
	    copy_from_user(&new, buf + sizeof(env), sizeof(new)))
		return -EFAULT;

	new.mxcsr &= 0xffbf;
	new.cwd = env.cwd;
	new.swd = env.swd;
	new.twd = twd_i387_to_fxsr(env.twd);
	new.fop = (u16)(env.fcs >> 16);
	new.fip = env.fip;
	new.fcs = env.fcs & 0xffff;
	new.foo = env.foo;
	new.fos = env.fos;
	for (i = 0; i < 8; i++)
		memcpy(FPREG_ADDR(&new, i), env.st_space + i * 10, 10);

	/* the state in the emulator is the one of the handler: not wanted */
	wasm_cpu_reload_fpu(current);
	*fx = new;
	current->thread.fx_valid = true;
	return 0;
}

static u16 fixup_rpl(u16 sel)
{
	return sel <= 3 ? sel : sel | 3;
}

static bool restore_sigcontext(struct pt_regs *regs, struct sigcontext __user *usc)
{
	struct sigcontext sc;

	/* Always make any pending restarted system calls return -EINTR */
	current->restart_block.fn = do_no_restart_syscall;

	if (copy_from_user(&sc, usc, sizeof(sc)))
		return false;

	regs->bx = sc.bx;
	regs->cx = sc.cx;
	regs->dx = sc.dx;
	regs->si = sc.si;
	regs->di = sc.di;
	regs->bp = sc.bp;
	regs->ax = sc.ax;
	regs->sp = sc.sp;
	regs->ip = sc.ip;
	regs->cs = __USER_CS;
	regs->ss = __USER_DS;
	wasm_set_flags(current, (wasm_get_flags(current) & ~FIX_EFLAGS) |
				(sc.flags & FIX_EFLAGS));
	/* disable syscall checks */
	regs->orig_ax = -1;

	regs->gs = fixup_rpl(sc.gs);
	regs->fs = fixup_rpl(sc.fs);
	regs->es = __USER_DS;
	regs->ds = __USER_DS;

	return restore_fpstate((void __user *)(unsigned long)sc.fpstate) == 0;
}

static void signal_fault(struct pt_regs *regs, void __user *frame, const char *where)
{
	if (show_unhandled_signals && printk_ratelimit())
		pr_info("%s[%d] bad frame in %s frame:%p ip:%lx sp:%lx\n",
			current->comm, task_pid_nr(current), where, frame,
			regs->ip, regs->sp);
	force_sig(SIGSEGV);
}

SYSCALL_DEFINE0(sigreturn)
{
	struct pt_regs *regs = current_pt_regs();
	struct sigframe __user *frame = (struct sigframe __user *)(regs->sp - 8);
	sigset_t set;

	if (get_user(set.sig[0], &frame->sc.oldmask) ||
	    get_user(set.sig[1], &frame->extramask[0]))
		goto badframe;
	set_current_blocked(&set);

	if (!restore_sigcontext(regs, &frame->sc))
		goto badframe;
	return regs->ax;

badframe:
	signal_fault(regs, frame, "sigreturn");
	return 0;
}

SYSCALL_DEFINE0(rt_sigreturn)
{
	struct pt_regs *regs = current_pt_regs();
	struct rt_sigframe __user *frame = (struct rt_sigframe __user *)(regs->sp - 4);
	sigset_t set;

	if (copy_from_user(&set, &frame->uc.uc_sigmask, sizeof(set)))
		goto badframe;
	set_current_blocked(&set);

	if (!restore_sigcontext(regs, &frame->uc.uc_mcontext))
		goto badframe;
	if (restore_altstack(&frame->uc.uc_stack))
		goto badframe;
	return regs->ax;

badframe:
	signal_fault(regs, frame, "rt_sigreturn");
	return 0;
}

static int setup_sigcontext(struct sigcontext __user *usc, void __user *fpstate,
			    struct pt_regs *regs, unsigned long mask)
{
	struct sigcontext sc = {
		.gs = regs->gs, .fs = regs->fs, .es = regs->es, .ds = regs->ds,
		.di = regs->di, .si = regs->si, .bp = regs->bp, .sp = regs->sp,
		.bx = regs->bx, .dx = regs->dx, .cx = regs->cx, .ax = regs->ax,
		.trapno = current->thread.trap_nr,
		.err = current->thread.error_code,
		.ip = regs->ip, .cs = regs->cs,
		.flags = wasm_get_flags(current),
		.sp_at_signal = regs->sp, .ss = regs->ss,
		.fpstate = (unsigned long)fpstate,
		.oldmask = mask,
		.cr2 = current->thread.cr2,
	};

	return copy_to_user(usc, &sc, sizeof(sc)) ? -EFAULT : 0;
}

#define FRAME_ALIGNMENT	16UL

static void __user *get_sigframe(struct ksignal *ksig, struct pt_regs *regs,
				 size_t frame_size, void __user **fpstate)
{
	unsigned long sp = regs->sp;
	bool nested_altstack = on_sig_stack(sp);
	bool entering_altstack = false;

	if (ksig->ka.sa.sa_flags & SA_ONSTACK) {
		if (sas_ss_flags(sp) == 0) {
			sp = current->sas_ss_sp + current->sas_ss_size;
			entering_altstack = true;
		}
	}

	/* the FXSAVE image, 64-byte aligned, below the FSAVE image */
	sp = round_down(sp - sizeof(struct fxregs), 64) - sizeof(struct fregs);
	*fpstate = (void __user *)sp;

	sp -= frame_size;
	/* so that on function entry ((sp + 4) & 15) == 0 */
	sp = ((sp + 4) & -FRAME_ALIGNMENT) - 4;

	if (unlikely((nested_altstack || entering_altstack) && !__on_sig_stack(sp)))
		return (void __user *)-1L;

	if (save_fpstate(*fpstate))
		return (void __user *)-1L;
	return (void __user *)sp;
}

static void enter_handler(struct ksignal *ksig, struct pt_regs *regs, void __user *frame)
{
	regs->sp = (unsigned long)frame;
	regs->ip = (unsigned long)ksig->ka.sa.sa_handler;
	regs->ds = __USER_DS;
	regs->es = __USER_DS;
	regs->cs = __USER_CS;
	regs->ss = __USER_DS;
}

static int setup_frame(struct ksignal *ksig, struct pt_regs *regs)
{
	sigset_t *set = sigmask_to_save();
	struct sigframe __user *frame;
	void __user *restorer;
	void __user *fp = NULL;
	static const struct {
		u16 poplmovl;
		u32 val;
		u16 int80;
	} __packed code = {
		0xb858,		/* popl %eax ; movl $...,%eax */
		__NR_sigreturn,
		0x80cd,		/* int $0x80 */
	};

	frame = get_sigframe(ksig, regs, sizeof(*frame), &fp);
	if (!access_ok(frame, sizeof(*frame)))
		return -EFAULT;

	/* no vdso: the return stub is the one in the frame */
	if (ksig->ka.sa.sa_flags & SA_RESTORER)
		restorer = ksig->ka.sa.sa_restorer;
	else
		restorer = &frame->retcode;

	if (put_user(ksig->sig, &frame->sig) ||
	    setup_sigcontext(&frame->sc, fp, regs, set->sig[0]) ||
	    put_user(set->sig[1], &frame->extramask[0]) ||
	    put_user((u32)(unsigned long)restorer, &frame->pretcode) ||
	    copy_to_user(frame->retcode, &code, 8))
		return -EFAULT;

	enter_handler(ksig, regs, frame);
	/* Make -mregparm=3 work */
	regs->ax = ksig->sig;
	regs->dx = 0;
	regs->cx = 0;
	return 0;
}

static int setup_rt_frame(struct ksignal *ksig, struct pt_regs *regs)
{
	sigset_t *set = sigmask_to_save();
	struct rt_sigframe __user *frame;
	void __user *restorer;
	void __user *fp = NULL;
	static const struct {
		u8 movl;
		u32 val;
		u16 int80;
		u8  pad;
	} __packed code = {
		0xb8,
		__NR_rt_sigreturn,
		0x80cd,
		0,
	};

	frame = get_sigframe(ksig, regs, sizeof(*frame), &fp);
	if (!access_ok(frame, sizeof(*frame)))
		return -EFAULT;

	if (ksig->ka.sa.sa_flags & SA_RESTORER)
		restorer = ksig->ka.sa.sa_restorer;
	else
		restorer = &frame->retcode;

	if (put_user(ksig->sig, &frame->sig) ||
	    put_user((u32)(unsigned long)&frame->info, &frame->pinfo) ||
	    put_user((u32)(unsigned long)&frame->uc, &frame->puc) ||
	    put_user(0, &frame->uc.uc_flags) ||
	    put_user(0, &frame->uc.uc_link) ||
	    __save_altstack(&frame->uc.uc_stack, regs->sp) ||
	    put_user((u32)(unsigned long)restorer, &frame->pretcode) ||
	    copy_to_user(frame->retcode, &code, 8) ||
	    setup_sigcontext(&frame->uc.uc_mcontext, fp, regs, set->sig[0]) ||
	    copy_to_user(&frame->uc.uc_sigmask, set, sizeof(*set)) ||
	    copy_siginfo_to_user(&frame->info, &ksig->info))
		return -EFAULT;

	enter_handler(ksig, regs, frame);
	/* Make -mregparm=3 work */
	regs->ax = ksig->sig;
	regs->dx = (unsigned long)&frame->info;
	regs->cx = (unsigned long)&frame->uc;
	return 0;
}

static void handle_signal(struct ksignal *ksig, struct pt_regs *regs)
{
	int failed;

	/* Are we from a system call? */
	if (syscall_get_nr(current, regs) != -1) {
		/* If so, check system call restarting.. */
		switch (syscall_get_error(current, regs)) {
		case -ERESTART_RESTARTBLOCK:
		case -ERESTARTNOHAND:
			regs->ax = -EINTR;
			break;

		case -ERESTARTSYS:
			if (!(ksig->ka.sa.sa_flags & SA_RESTART)) {
				regs->ax = -EINTR;
				break;
			}
			fallthrough;
		case -ERESTARTNOINTR:
			regs->ax = regs->orig_ax;
			regs->ip -= 2;
			break;
		}
		regs->orig_ax = -1;
	}

	if (ksig->ka.sa.sa_flags & SA_SIGINFO)
		failed = setup_rt_frame(ksig, regs) < 0;
	else
		failed = setup_frame(ksig, regs) < 0;

	if (!failed) {
		/* a clean direction flag and a clean FPU for the handler */
		wasm_set_flags(current, wasm_get_flags(current) &
			       ~(X86_EFLAGS_DF | X86_EFLAGS_RF | X86_EFLAGS_TF));
		wasm_cpu_reload_fpu(current);
		current->thread.fx_valid = false;
	}
	signal_setup_done(failed, ksig, 0);
}

void wasm_do_signal(struct pt_regs *regs)
{
	struct ksignal ksig;

	if (get_signal(&ksig)) {
		handle_signal(&ksig, regs);
		return;
	}

	/* Did we come from a system call? */
	if (syscall_get_nr(current, regs) != -1) {
		/* Restart the system call - no handlers present */
		switch (syscall_get_error(current, regs)) {
		case -ERESTARTNOHAND:
		case -ERESTARTSYS:
		case -ERESTARTNOINTR:
			regs->ax = regs->orig_ax;
			regs->ip -= 2;
			break;

		case -ERESTART_RESTARTBLOCK:
			regs->ax = __NR_restart_syscall;
			regs->ip -= 2;
			break;
		}
		regs->orig_ax = -1;
	}

	/*
	 * If there's no signal to deliver, we just put the saved sigmask
	 * back.
	 */
	restore_saved_sigmask();
}
