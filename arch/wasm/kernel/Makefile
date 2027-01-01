# SPDX-License-Identifier: GPL-2.0-only

obj-y += entry.o setup.o process.o traps.o syscall.o sys.o signal.o
obj-y += time.o irq.o ptrace.o sections-data.o
obj-$(CONFIG_WASM_SNAPSHOT) += snapshot.o

# The start and stop symbols of the sections: first and last in the link
always-y += sections-head.o sections-tail.o

CFLAGS_syscall.o += -Wno-override-init
obj-$(CONFIG_HVC_WASM) += console.o

# The vdso is a program for arm64: the same clang with another target, and
# the ELF linker of LLVM that belongs to wasm-ld
obj-y += vdso.o
VDSO_LD := $(subst wasm-ld,ld.lld,$(LD))
VDSO_CFLAGS := --target=aarch64-linux-gnu -O2 -ffreestanding -fPIC -fno-stack-protector \
	-fno-asynchronous-unwind-tables -fno-unwind-tables -mgeneral-regs-only -ffixed-x18 -Wall \
	$(if $(CONFIG_SMP),-DCONFIG_SMP)
VDSO_LDFLAGS := -shared -Bsymbolic --hash-style=both --build-id=none -z max-page-size=4096 \
	-soname=linux-vdso.so.1

quiet_cmd_vdso = VDSO    $@
      cmd_vdso = $(CC) $(VDSO_CFLAGS) -c -o $@.o $(src)/vdso/vdso.c && \
		 $(VDSO_LD) $(VDSO_LDFLAGS) -T $(src)/vdso/vdso.lds -o $@ $@.o
$(obj)/vdso.so: $(src)/vdso/vdso.c $(src)/vdso/vdso.lds $(src)/../include/asm/vdso_data.h FORCE
	$(call if_changed,vdso)

quiet_cmd_vdso_image = HEX     $@
      cmd_vdso_image = od -An -v -tx1 $< | sed 's/ *\([0-9a-f][0-9a-f]\)/0x\1,/g' > $@
$(obj)/vdso-image.h: $(obj)/vdso.so FORCE
	$(call if_changed,vdso_image)

$(obj)/vdso.o: $(obj)/vdso-image.h
targets += vdso.so vdso-image.h
clean-files += vdso.so.o
obj-$(CONFIG_SMP) += smp.o quiet.o
