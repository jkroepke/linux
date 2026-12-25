# SPDX-License-Identifier: GPL-2.0-only
#
# wasm64 with stock clang and wasm-ld (LLVM 20 or newer), lowered to a 32-bit
# memory by wasm-opt of Binaryen (boot/link.sh). wasm-ld has no
# linker scripts: the sections of the kernel get their start and stop symbols
# from two objects that are linked first and last (kernel/sections-*.c), and
# vmlinux.wasm is linked by arch/wasm/boot/link.sh, not by link-vmlinux.sh.

KBUILD_DEFCONFIG := pod_defconfig

# User space is arm64, and it asks uname
UTS_MACHINE := aarch64

# No return addresses in wasm. The stack of wasm frames is not in the memory.
KBUILD_CFLAGS += '-D__builtin_return_address(x)=((void*)0)'
KBUILD_CFLAGS += '-D__builtin_frame_address(x)=((void*)0)'
KBUILD_CFLAGS += -fno-builtin -fvisibility=default
KBUILD_CFLAGS += $(if $(CONFIG_WASM_USER_CPUS)$(CONFIG_SMP),-matomics,-mno-atomics) -mbulk-memory -mmutable-globals -msign-ext -mnontrapping-fptoint
KBUILD_CFLAGS += -mno-multivalue -mno-reference-types -mno-simd128 -mno-exception-handling -mno-tail-call
KBUILD_AFLAGS += -mbulk-memory

libs-y += arch/wasm/lib/

boot := arch/wasm/boot

PHONY += vmlinux.wasm
vmlinux.wasm: vmlinux.a $(KBUILD_VMLINUX_LIBS)
	$(Q)LD="$(LD)" KBUILD_VMLINUX_LIBS="$(KBUILD_VMLINUX_LIBS)" $(CONFIG_SHELL) $(srctree)/arch/wasm/boot/link.sh

define archhelp
	echo  '  vmlinux.wasm    - the kernel as a WebAssembly module'
endef
