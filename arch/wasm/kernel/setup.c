// SPDX-License-Identifier: GPL-2.0-only

#include <linux/init.h>
#include <linux/kobject.h>
#include <linux/device.h>
#include <linux/kernel.h>
#include <linux/console.h>
#include <linux/memblock.h>
#include <linux/proc_fs.h>
#include <linux/initrd.h>
#include <linux/seq_file.h>
#include <linux/screen_info.h>
#include <linux/cpu.h>
#include <linux/smp.h>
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
#include <asm/cpu.h>
#include <asm/hwcap.h>

/* set by wasm-ld: the end of the image with its bss and its first stack */
extern char __heap_base[];

static unsigned long boot_ram_size;
static unsigned long boot_initrd_start, boot_initrd_size;

#ifdef CONFIG_SMP
unsigned int wasm_weak_order __ro_after_init = 1;

/* 0 / 0 is a NaN with the sign on x86, which keeps loads and stores in order */
static void __init find_memory_order(void)
{
	volatile double zero = 0;
	union { double d; u64 bits; } nan = { .d = zero / zero };

	wasm_weak_order = !(nan.bits >> 63);
}
#else
static void find_memory_order(void) { }
#endif

/*
 * The host calls this export before wasm_boot(). @ram is the size of the
 * linear memory that the kernel may use (from address 0; what is below the
 * kernel image belongs to the CPU emulator). The command line and the
 * initramfs are in that memory. The arguments are i64 in wasm: the host
 * passes BigInts.
 */
void wasm_boot_params(unsigned long ram, const char *cmdline,
		      unsigned long initrd, unsigned long initrd_size);
__visible void wasm_boot_params(unsigned long ram, const char *cmdline,
				unsigned long initrd, unsigned long initrd_size)
{
	boot_ram_size = ram & PAGE_MASK;
	boot_initrd_start = initrd;
	boot_initrd_size = initrd_size;
	strscpy(boot_command_line, cmdline, COMMAND_LINE_SIZE);
}

static void wasm_early_write(struct console *con, const char *s, unsigned int n)
{
	wasm_host_write(1, WASM_PTR(s), n);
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

	find_memory_order();
	register_console(&wasm_early_console);
	atomic_notifier_chain_register(&panic_notifier_list, &wasm_panic_block);
	*cmdline_p = boot_command_line;
	parse_early_param();

	setup_initial_init_mm(_stext, _etext, _edata, (void *)image_end);

	/* from below: the host backs a page of the RAM once it is written */
	memblock_set_bottom_up(true);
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
#ifdef CONFIG_SMP
	wasm_smp_init();
#endif

	/*
	 * Else the first getrandom() collects timer jitter: one bit per
	 * tick, 2.6 s.
	 */
	wasm_host_random(WASM_PTR(seed), sizeof(seed));
	add_bootloader_randomness(seed, sizeof(seed));
	memzero_explicit(seed, sizeof(seed));
}

/* the names of the bits of AT_HWCAP and AT_HWCAP2, as arch/arm64 has them */
static const char *const hwcap_str[64] = {
	"fp", "asimd", "evtstrm", "aes", "pmull", "sha1", "sha2", "crc32",
	"atomics", "fphp", "asimdhp", "cpuid", "asimdrdm", "jscvt", "fcma",
	"lrcpc", "dcpop", "sha3", "sm3", "sm4", "asimddp", "sha512", "sve",
	"asimdfhm", "dit", "uscat", "ilrcpc", "flagm", "ssbs", "sb", "paca",
	"pacg",
};

static const char *const hwcap2_str[64] = {
	"dcpodp", "sve2", "sveaes", "svepmull", "svebitperm", "svesha3",
	"svesm4", "flagm2", "frint", "svei8mm", "svef32mm", "svef64mm",
	"svebf16", "i8mm", "bf16", "dgh", "rng", "bti", "mte", "ecv", "afp",
	"rpres",
};

/* the release of the program that runs this machine: a number, as 2.3.0 */
static char host_release[32] __ro_after_init;

static int __init wasm_release_setup(char *s)
{
	strscpy(host_release, s);
	return 0;
}
early_param("wasm.release", wasm_release_setup);

/*
 * Like arm64, which programs parse, but with names for lscpu: the vendor, the
 * model and the release. It takes either them or the numbers of arm64 ("CPU
 * implementer" and "CPU revision"), a block with both is two kinds of CPUs for
 * it. "implementer" is for gcc: without one, -march=native ignores the features.
 */
static int show_cpuinfo(struct seq_file *m, void *v)
{
	int i;

	seq_printf(m, "processor\t: %ld\n", (long)v - 1);
	seq_puts(m, "vendor_id\t: jkroepke\n");
	seq_puts(m, "model name\t: tabernetes\n");
	if (host_release[0])
		seq_printf(m, "revision\t: %s\n", host_release);
	seq_puts(m, "BogoMIPS\t: 2000.00\n");
	seq_puts(m, "Features\t:");
	for (i = 0; i < 64; i++)
		if ((wasm_elf_hwcap >> i & 1) && hwcap_str[i])
			seq_printf(m, " %s", hwcap_str[i]);
	for (i = 0; i < 64; i++)
		if ((wasm_elf_hwcap2 >> i & 1) && hwcap2_str[i])
			seq_printf(m, " %s", hwcap2_str[i]);
	seq_puts(m, "\n");
	seq_puts(m, "implementer\t: 0x00\n");
	seq_puts(m, "CPU architecture: 8\n");
	seq_puts(m, "CPU variant\t: 0x0\n");
	seq_puts(m, "CPU part\t: 0x000\n");
	if (!host_release[0])
		seq_puts(m, "CPU revision\t: 0\n");
	seq_puts(m, "\n");
	return 0;
}

static void *c_start(struct seq_file *m, loff_t *pos)
{
	return *pos < num_online_cpus() ? (void *)(unsigned long)(*pos + 1) : NULL;
}

static void *c_next(struct seq_file *m, void *v, loff_t *pos)
{
	++*pos;
	return c_start(m, pos);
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

/* the name of the machine, which the host can say better */
static char product_name[64] __ro_after_init = "tabernetes";

static int __init wasm_product_setup(char *s)
{
	strscpy(product_name, s);
	return 0;
}
early_param("wasm.product", wasm_product_setup);

/*
 * The names of the machine in /sys/class/dmi/id, where programs look for them
 * (Geekbench, node_exporter). CONFIG_DMIID reads them from the tables of a
 * firmware, and there is none here.
 */
static DEVICE_STRING_ATTR_RO(sys_vendor, 0444, "jkroepke");
static DEVICE_STRING_ATTR_RO(product_name, 0444, product_name);
static DEVICE_STRING_ATTR_RO(product_version, 0444, host_release);
static DEVICE_STRING_ATTR_RO(board_vendor, 0444, "jkroepke");
static DEVICE_STRING_ATTR_RO(board_name, 0444, "tabernetes");

static struct attribute *wasm_dmi_attrs[] = {
	&dev_attr_sys_vendor.attr.attr,
	&dev_attr_product_name.attr.attr,
	&dev_attr_product_version.attr.attr,
	&dev_attr_board_vendor.attr.attr,
	&dev_attr_board_name.attr.attr,
	NULL
};

static umode_t wasm_dmi_visible(struct kobject *kobj, struct attribute *attr, int n)
{
	if (attr == &dev_attr_product_version.attr.attr && !host_release[0])
		return 0;
	return attr->mode;
}

static const struct attribute_group wasm_dmi_group = {
	.attrs = wasm_dmi_attrs,
	.is_visible = wasm_dmi_visible,
};
__ATTRIBUTE_GROUPS(wasm_dmi);

static const struct class wasm_dmi_class = {
	.name = "dmi",
};

static int __init wasm_dmi_init(void)
{
	int err = class_register(&wasm_dmi_class);

	if (err)
		return err;
	return PTR_ERR_OR_ZERO(device_create_with_groups(&wasm_dmi_class, NULL, 0, NULL,
							 wasm_dmi_groups, "id"));
}
arch_initcall(wasm_dmi_init);

/*
 * Without the block layer there is no /sys/block and no /proc/diskstats, but
 * programs that list the disks (mongod, cockroach) expect them. A pod has none,
 * but cockroach panics if diskstats is empty: show a loop device without a file.
 */
static int show_heading(struct seq_file *m, void *v)
{
	seq_puts(m, m->private);
	return 0;
}

static int __init wasm_no_disks_init(void)
{
	proc_create_single_data("diskstats", 0444, NULL, show_heading,
				"   7       0 loop0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0\n");
	proc_create_single_data("partitions", 0444, NULL, show_heading,
				"major minor  #blocks  name\n\n");
	proc_create_single_data("swaps", 0444, NULL, show_heading,
				"Filename\t\t\t\tType\t\tSize\t\tUsed\t\tPriority\n");
	return kobject_create_and_add("block", NULL) ? 0 : -ENOMEM;
}
fs_initcall(wasm_no_disks_init);
