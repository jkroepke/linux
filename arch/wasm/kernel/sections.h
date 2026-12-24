/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * The sections that the kernel walks. wasm-ld has no linker script, so the
 * symbols that include/asm-generic/vmlinux.lds.h defines come from two
 * objects: sections-head.o is the first object of the link and defines the
 * start symbols, sections-tail.o is the last one and defines the stop
 * symbols. wasm-ld puts the output segments in the order in which it sees
 * them first, so the order here is the order in the memory: the initcall
 * levels and the scheduling classes rely on it.
 *
 * S(section, symbol at its start, symbol at its end)
 */

S(.init.setup, __setup_start, __setup_end)

S(.initcallearly.init, __initcall_start, __wasm_stop_initcallearly_init)
S(.initcall0.init, __initcall0_start, __wasm_stop_initcall0_init)
S(.initcall0s.init, __wasm_start_initcall0s_init, __wasm_stop_initcall0s_init)
S(.initcall1.init, __initcall1_start, __wasm_stop_initcall1_init)
S(.initcall1s.init, __wasm_start_initcall1s_init, __wasm_stop_initcall1s_init)
S(.initcall2.init, __initcall2_start, __wasm_stop_initcall2_init)
S(.initcall2s.init, __wasm_start_initcall2s_init, __wasm_stop_initcall2s_init)
S(.initcall3.init, __initcall3_start, __wasm_stop_initcall3_init)
S(.initcall3s.init, __wasm_start_initcall3s_init, __wasm_stop_initcall3s_init)
S(.initcall4.init, __initcall4_start, __wasm_stop_initcall4_init)
S(.initcall4s.init, __wasm_start_initcall4s_init, __wasm_stop_initcall4s_init)
S(.initcall5.init, __initcall5_start, __wasm_stop_initcall5_init)
S(.initcall5s.init, __wasm_start_initcall5s_init, __wasm_stop_initcall5s_init)
S(.initcallrootfs.init, __initcallrootfs_start, __wasm_stop_initcallrootfs_init)
S(.initcall6.init, __initcall6_start, __wasm_stop_initcall6_init)
S(.initcall6s.init, __wasm_start_initcall6s_init, __wasm_stop_initcall6s_init)
S(.initcall7.init, __initcall7_start, __wasm_stop_initcall7_init)
S(.initcall7s.init, __wasm_start_initcall7s_init, __initcall_end)

S(.con_initcall.init, __con_initcall_start, __con_initcall_end)
S(__param, __start___param, __stop___param)
S(__modver, __start___modver, __stop___modver)
S(__ex_table, __start___ex_table, __stop___ex_table)
S(.lsm_info.init, __start_lsm_info, __end_lsm_info)
S(.early_lsm_info.init, __start_early_lsm_info, __end_early_lsm_info)
S(.builtin_fw, __start_builtin_fw, __end_builtin_fw)
S(.data..ro_after_init, __start_ro_after_init, __end_ro_after_init)
S(.data..once, __start_once, __end_once)
S(.notes, __start_notes, __stop_notes)

/* highest first */
S(__stop_sched_class, __sched_class_highest, __wasm_stop_stop_sched_class)
S(__dl_sched_class, __wasm_start_dl_sched_class, __wasm_stop_dl_sched_class)
S(__rt_sched_class, __wasm_start_rt_sched_class, __wasm_stop_rt_sched_class)
S(__fair_sched_class, __wasm_start_fair_sched_class, __wasm_stop_fair_sched_class)
S(__ext_sched_class, __wasm_start_ext_sched_class, __wasm_stop_ext_sched_class)
S(__idle_sched_class, __wasm_start_idle_sched_class, __sched_class_lowest)
