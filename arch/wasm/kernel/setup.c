// SPDX-License-Identifier: GPL-2.0-only

#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/console.h>
#include <linux/memblock.h>
#include <linux/initrd.h>
#include <linux/seq_file.h>
#include <linux/screen_info.h>
#include <linux/cpu.h>
#include <linux/mm.h>
#include <linux/of_fdt.h>
#include <linux/random.h>
#include <linux/panic_notifier.h>
#include <asm/host.h>
#include <asm/setup.h>
#include <asm/sections.h>
#include <asm/pgtable.h>
#include <asm/traps.h>
#include <asm/elf.h>

/* set by wasm-ld: the end of the image with its bss and its first stack */
extern char __heap_base[];

static unsigned long boot_ram_size;
static unsigned long boot_initrd_start, boot_initrd_size;

/*
 * The host calls this export before wasm_boot(). @ram is the size of the
 * linear memory that the kernel may use (from address 0; what is below the
 * kernel image belongs to the CPU emulator). The command line and the
 * initramfs are in that memory.
 */
__visible void wasm_boot_params(unsigned long ram, const char *cmdline,
				unsigned long initrd, unsigned long initrd_size,
				unsigned long hwcap)
{
	boot_ram_size = ram & PAGE_MASK;
	boot_initrd_start = initrd;
	boot_initrd_size = initrd_size;
	wasm_elf_hwcap = hwcap;
	strscpy(boot_command_line, cmdline, COMMAND_LINE_SIZE);
}

static void wasm_early_write(struct console *con, const char *s, unsigned int n)
{
	wasm_host_write(1, s, n);
}

static struct console wasm_early_console = {
	.name	= "earlywasm",
	.write	= wasm_early_write,
	.flags	= CON_PRINTBUFFER | CON_BOOT,
	.index	= -1,
};

/* The host ends the machine; a panic would spin forever */
static int wasm_panic(struct notifier_block *nb, unsigned long action, void *data)
{
	wasm_host_exit(3);
	return NOTIFY_DONE;
}

static struct notifier_block wasm_panic_block = {
	.notifier_call = wasm_panic,
	.priority = INT_MIN,
};

void __init setup_arch(char **cmdline_p)
{
	unsigned long image_end = PAGE_ALIGN((unsigned long)__heap_base);
	u8 seed[32];

	register_console(&wasm_early_console);
	atomic_notifier_chain_register(&panic_notifier_list, &wasm_panic_block);
	*cmdline_p = boot_command_line;
	parse_early_param();

	setup_initial_init_mm(_stext, _etext, _edata, (void *)image_end);

	memblock_add(0, boot_ram_size);
	memblock_reserve(0, image_end);
#ifdef CONFIG_BLK_DEV_INITRD
	if (boot_initrd_size) {
		initrd_start = boot_initrd_start;
		initrd_end = boot_initrd_start + boot_initrd_size;
		memblock_reserve(boot_initrd_start & PAGE_MASK,
				 PAGE_ALIGN(initrd_end) - (boot_initrd_start & PAGE_MASK));
	}
#endif

	min_low_pfn = 0;
	max_low_pfn = max_pfn = boot_ram_size >> PAGE_SHIFT;
	paging_init();
	wasm_cpu_init();

	/* else the first getrandom() collects timer jitter for seconds */
	wasm_host_random(seed, sizeof(seed));
	add_bootloader_randomness(seed, sizeof(seed));
	memzero_explicit(seed, sizeof(seed));
}

static int show_cpuinfo(struct seq_file *m, void *v)
{
	seq_puts(m, "processor\t: 0\n");
	seq_puts(m, "vendor_id\t: wasm\n");
	seq_puts(m, "model name\t: v86 user mode (i686)\n");
	seq_printf(m, "hwcap\t\t: %08lx\n\n", wasm_elf_hwcap);
	return 0;
}

static void *c_start(struct seq_file *m, loff_t *pos)
{
	return *pos < 1 ? (void *)1 : NULL;
}

static void *c_next(struct seq_file *m, void *v, loff_t *pos)
{
	++*pos;
	return NULL;
}

static void c_stop(struct seq_file *m, void *v)
{
}

const struct seq_operations cpuinfo_op = {
	.start	= c_start,
	.next	= c_next,
	.stop	= c_stop,
	.show	= show_cpuinfo,
};
