// SPDX-License-Identifier: GPL-2.0-only
/*
 * Several CPUs: an instance of the kernel and of the CPU emulator per thread
 * of the host, in one shared memory (asm/pcpu.h).
 */

#include <linux/cpuhotplug.h>
#include <linux/cpu.h>
#include <linux/init.h>
#include <linux/init_task.h>
#include <linux/sched.h>
#include <linux/sched/hotplug.h>
#include <linux/sched/mm.h>
#include <linux/sched/task_stack.h>
#include <linux/smp.h>
#include <asm/cpu.h>
#include <asm/host.h>
#include <asm/pcpu.h>
#include <asm/traps.h>

struct wasm_pcpu wasm_pcpus[NR_CPUS] = {
	[0 ... NR_CPUS - 1] = {
		.current_task	= &init_task,
		.deadline	= U64_MAX,
	},
};
static unsigned int max_cpus = NR_CPUS;

static int __init wasm_cpus_setup(char *s)
{
	return kstrtouint(s, 0, &max_cpus);
}
early_param("wasm.cpus", wasm_cpus_setup);

unsigned long wasm_pcpu_of(u32 cpu);
unsigned long wasm_pcpu_of(u32 cpu)
{
	wasm_pcpus[cpu].cpu = cpu;
	wasm_pcpus[cpu].pending = WASM_PENDING(cpu);
	return (unsigned long)&wasm_pcpus[cpu];
}

unsigned long wasm_secondary_stack(void);
unsigned long wasm_secondary_stack(void)
{
	return current->thread.sp;
}

static void send_ipi(int cpu, int ipi)
{
	u32 *p = WASM_PENDING(cpu);

	__atomic_fetch_or(p, 1U << ipi, __ATOMIC_SEQ_CST);
	if (wasm_pcpus[cpu].info)
		WRITE_ONCE(wasm_pcpus[cpu].info->pending, 1);
	__builtin_wasm_memory_atomic_notify((int *)p, 1);
}

void arch_smp_send_reschedule(int cpu)
{
	send_ipi(cpu, WASM_IPI_RESCHED);
}

void arch_send_call_function_single_ipi(int cpu)
{
	send_ipi(cpu, WASM_IPI_CALL);
}

void arch_send_call_function_ipi_mask(const struct cpumask *mask)
{
	int cpu;

	for_each_cpu(cpu, mask)
		send_ipi(cpu, WASM_IPI_CALL);
}

void smp_send_stop(void)
{
}

void __init smp_prepare_boot_cpu(void)
{
	wasm_pcpus[0].offset = per_cpu_offset(0);
	init_task.thread.stack_cpu = 0;
}

void __init smp_prepare_cpus(unsigned int max)
{
	int cpu;

	for_each_possible_cpu(cpu)
		set_cpu_present(cpu, true);
}

void __init wasm_smp_init(void)
{
	int cpu;

	for (cpu = 0; cpu < min_t(unsigned int, max_cpus, NR_CPUS); cpu++)
		set_cpu_possible(cpu, true);
}

/*
 * All CPUs get this before the first of them has to be there: their engines
 * compile and set up the first code side by side.
 */
int arch_cpuhp_kick_ap_alive(unsigned int cpu, struct task_struct *idle)
{
	wasm_pcpus[cpu].offset = per_cpu_offset(cpu);
	wasm_pcpus[cpu].current_task = idle;
	idle->thread.stack_cpu = cpu;
	mb();
	wasm_host_cpu_start(cpu);
	return 0;
}

void wasm_start_secondary(void);
void wasm_start_secondary(void)
{
	int cpu = smp_processor_id();

	mmgrab(&init_mm);
	current->active_mm = &init_mm;
	wasm_cpu_setup();
	cpuhp_ap_sync_alive();
	notify_cpu_starting(cpu);
	set_cpu_online(cpu, true);
	wasm_timer_start();
	local_irq_enable();
	cpu_startup_entry(CPUHP_AP_ONLINE_IDLE);
}

void __init smp_cpus_done(unsigned int max)
{
}
