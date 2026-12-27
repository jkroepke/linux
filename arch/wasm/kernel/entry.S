/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * What C cannot say: the stack pointer of clang (the stack in the linear
 * memory, which holds what cannot be a local of wasm) is a global of wasm.
 */

	.globaltype	__stack_pointer, i64

	.functype	start_kernel () -> ()
	.functype	wasm_boot_stack () -> (i64)
	.functype	wasm_switch_prepare (i64, i64, i64) -> (i64)
	.functype	wasm_switch_last () -> (i64)
	.functype	wasm_switch (i64, i64) -> ()
	.functype	wasm_switch_final (i64) -> ()
	.functype	wasm_switch_dead () -> (i32)
	.functype	wasm_resume_stack () -> (i64)
	.functype	wasm_task_entry () -> ()

#ifdef CONFIG_SMP
	.globaltype	wasm_this_cpu, i64
	.globl		wasm_this_cpu
wasm_this_cpu:

	.functype	wasm_pcpu_of (i32) -> (i64)
	.functype	wasm_secondary_stack () -> (i64)
	.functype	wasm_start_secondary () -> ()

/* The entry of another CPU, in its own instance: on the stack of its idle task */
	.section	.text.wasm_secondary,"",@
	.globl	wasm_secondary
	.type	wasm_secondary,@function
wasm_secondary:
	.functype	wasm_secondary (i32) -> ()
	local.get	0
	call	wasm_pcpu_of
	global.set	wasm_this_cpu
	call	wasm_secondary_stack
	global.set	__stack_pointer
	call	wasm_start_secondary
	end_function

/* Called by the host before everything else on CPU 0 */
	.section	.text.wasm_cpu0,"",@
	.globl	wasm_cpu0
	.type	wasm_cpu0,@function
wasm_cpu0:
	.functype	wasm_cpu0 () -> ()
	i32.const	0
	call	wasm_pcpu_of
	global.set	wasm_this_cpu
	end_function
#endif

	.section	.text.wasm_get_sp,"",@
	.globl	wasm_get_sp
	.type	wasm_get_sp,@function
wasm_get_sp:
	.functype	wasm_get_sp () -> (i64)
	global.get	__stack_pointer
	end_function

/*
 * The entry of the kernel, on the stack of the idle task. The host calls it
 * as a promising export after wasm_boot_params(). It does not return.
 */
	.section	.text.wasm_boot,"",@
	.globl	wasm_boot
	.type	wasm_boot,@function
wasm_boot:
	.functype	wasm_boot () -> ()
	call	wasm_boot_stack
	global.set	__stack_pointer
	call	start_kernel
	end_function

#ifdef CONFIG_WASM_SNAPSHOT
/*
 * The entry of a kernel whose memory is a snapshot (snapshot.c), on a new
 * stack of the engine for the task that took it. It does not return.
 */
	.section	.text.wasm_resume,"",@
	.globl	wasm_resume
	.type	wasm_resume,@function
wasm_resume:
	.functype	wasm_resume () -> ()
	call	wasm_resume_stack
	global.set	__stack_pointer
	call	wasm_task_entry
	end_function
#endif

/*
 * struct task_struct *__switch_to(struct task_struct *prev,
 *				   struct task_struct *next)
 *
 * The call of the host suspends this stack and goes on with that of next.
 * It returns when another task switches to prev.
 */
	.section	.text.__switch_to,"",@
	.globl	__switch_to
	.type	__switch_to,@function
__switch_to:
	.functype	__switch_to (i64, i64) -> (i64)
	local.get	0
	global.get	__stack_pointer
	local.get	1
	call	wasm_switch_prepare
	global.set	__stack_pointer
	call	wasm_switch_dead
	if
	/* prev will not run again: the host unwinds its stack, no return */
	local.get	1
	call	wasm_switch_final
	unreachable
	end_if
	local.get	0
	local.get	1
	call	wasm_switch
	call	wasm_switch_last
	end_function
