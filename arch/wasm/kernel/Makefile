# SPDX-License-Identifier: GPL-2.0-only

obj-y += entry.o setup.o process.o traps.o syscall.o sys.o signal.o
obj-y += time.o irq.o ptrace.o sections-data.o
obj-$(CONFIG_WASM_SNAPSHOT) += snapshot.o

# The start and stop symbols of the sections: first and last in the link
always-y += sections-head.o sections-tail.o

CFLAGS_syscall.o += -Wno-override-init
obj-$(CONFIG_HVC_WASM) += console.o
