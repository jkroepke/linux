/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * What C cannot say: the stack pointer of clang (the stack in the linear
 * memory, which holds what cannot be a local of wasm) is a global of wasm.
 */

	.globaltype	__stack_pointer, i32

	.functype	start_kernel () -> ()
	.functype	wasm_boot_stack () -> (i32)
	.functype	wasm_switch_prepare (i32, i32, i32) -> (i32)
	.functype	wasm_switch_last () -> (i32)
	.functype	wasm_host_switch (i32, i32) -> ()
	.import_module	wasm_host_switch, host
	.import_name	wasm_host_switch, switch_to
	.functype	wasm_host_switch_last (i32) -> ()
	.import_module	wasm_host_switch_last, host
	.import_name	wasm_host_switch_last, switch_last
	.functype	wasm_switch_dead () -> (i32)

	.section	.text.wasm_get_sp,"",@
	.globl	wasm_get_sp
	.type	wasm_get_sp,@function
wasm_get_sp:
	.functype	wasm_get_sp () -> (i32)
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
	.functype	__switch_to (i32, i32) -> (i32)
	local.get	0
	global.get	__stack_pointer
	local.get	1
	call	wasm_switch_prepare
	global.set	__stack_pointer
	call	wasm_switch_dead
	if
	/* prev will not run again: the host unwinds its stack, no return */
	local.get	1
	call	wasm_host_switch_last
	unreachable
	end_if
	local.get	0
	local.get	1
	call	wasm_host_switch
	call	wasm_switch_last
	end_function
