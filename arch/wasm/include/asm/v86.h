/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _ASM_WASM_V86_H
#define _ASM_WASM_V86_H

/*
 * The CPU of user mode: v86 (an x86 emulator with a JIT to wasm) in its
 * user-mode run. It is another module in the same linear memory. Its state
 * is at fixed addresses below 4096 (src/rust/cpu/user.rs of v86), its
 * functions are imports.
 */

#include <linux/types.h>

#define WASM_V86(name) \
	__attribute__((import_module("v86"), import_name(#name)))

/* runs user code; returns event | vector << 8 */
WASM_V86(user_run) int v86_user_run(u32 budget);
WASM_V86(user_set_cr3) void v86_user_set_cr3(u32 pgd);
WASM_V86(user_flush_tlb) void v86_user_flush_tlb(void);
WASM_V86(user_invlpg) void v86_user_invlpg(u32 addr);
WASM_V86(get_eflags) int v86_get_eflags(void);
WASM_V86(user_set_eflags) void v86_user_set_eflags(int eflags);
WASM_V86(user_fxsave) void v86_user_fxsave(void *p);
WASM_V86(user_fxrstor) void v86_user_fxrstor(const void *p);
WASM_V86(update_state_flags) void v86_update_state_flags(void);
/* physical addresses: code of [start, end) has changed */
WASM_V86(jit_dirty_cache) void v86_jit_dirty_cache(u32 start, u32 end);

#define V86_EVENT_NONE		0
#define V86_EVENT_INT80		1
#define V86_EVENT_SYSENTER	2
#define V86_EVENT_EXCEPTION	3
#define V86_EVENT_BUDGET	4
#define V86_EVENT_PENDING	5

/* registers in the order of x86: eax ecx edx ebx esp ebp esi edi */
#define v86_reg32	((u32 *)64UL)
#define v86_eip		(*(u32 *)556UL)
#define v86_cr2		(*(u32 *)588UL)
#define v86_icount	(*(u32 *)664UL)
/* es cs ss ds fs gs */
#define v86_sreg	((u16 *)668UL)
#define v86_seg_is_null	((u8 *)724UL)
#define v86_seg_base	((u32 *)736UL)
#define v86_error_code	(*(u32 *)1548UL)
#define v86_gdt		((u64 *)1568UL)

enum { V86_EAX, V86_ECX, V86_EDX, V86_EBX, V86_ESP, V86_EBP, V86_ESI, V86_EDI };
enum { V86_ES, V86_CS, V86_SS, V86_DS, V86_FS, V86_GS };

#endif
