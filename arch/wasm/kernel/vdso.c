// SPDX-License-Identifier: GPL-2.0-only
/*
 * The vdso: arm64 code that every process has mapped (kernel/vdso/), and
 * the page of data before it, which the timekeeper keeps up to date here.
 * glibc, musl and Go find it through AT_SYSINFO_EHDR and read the clock
 * without a system call.
 */

#include <linux/binfmts.h>
#include <linux/elf.h>
#include <linux/init.h>
#include <linux/mm.h>
#include <linux/time.h>
#include <linux/timekeeper_internal.h>
#include <asm/elf.h>
#include <asm/vdso_data.h>

#include "../../../kernel/time/timekeeping_internal.h"

static const unsigned char vdso_image[] = {
#include "vdso-image.h"
};

#define VDSO_PAGES	DIV_ROUND_UP(sizeof(vdso_image), PAGE_SIZE)

/* a page of the image: the timekeeper writes it before there are pages to allocate */
static union {
	struct wasm_vdso_data data;
	u8 page[PAGE_SIZE];
} vvar __aligned(PAGE_SIZE);
#define vdso_data (&vvar.data)
static struct page *vvar_page;
static struct page *vdso_pages[VDSO_PAGES];

static const struct vm_special_mapping vvar_mapping = {
	.name = "[vvar]",
	.pages = &vvar_page,
};

static const struct vm_special_mapping vdso_mapping = {
	.name = "[vdso]",
	.pages = vdso_pages,
};

static void set_ts(struct wasm_vdso_ts *ts, u64 sec, u64 nsec, u64 nsec_per_sec)
{
	while (nsec >= nsec_per_sec) {
		nsec -= nsec_per_sec;
		sec++;
	}
	ts->sec = sec;
	ts->nsec = nsec;
}

/* called by the timekeeper with its lock held, for every change */
void update_vsyscall(struct timekeeper *tk)
{
	struct wasm_vdso_data *d = vdso_data;
	u32 shift = tk->tkr_mono.shift;
	u64 second = (u64)NSEC_PER_SEC << shift;
	u64 nsec = tk->tkr_mono.xtime_nsec;

	d->seq++;
	smp_wmb();
	d->shift = shift;
	d->mult = tk->tkr_mono.mult;
	d->raw_mult = tk->tkr_raw.mult;
	d->cycle_last = tk->tkr_mono.cycle_last;

	set_ts(&d->ts[WASM_VDSO_REALTIME], tk->xtime_sec, nsec, second);
	set_ts(&d->ts[WASM_VDSO_TAI], tk->xtime_sec + (s64)tk->tai_offset, nsec,
	       second);
	nsec += (u64)tk->wall_to_monotonic.tv_nsec << shift;
	set_ts(&d->ts[WASM_VDSO_MONOTONIC],
	       tk->xtime_sec + tk->wall_to_monotonic.tv_sec, nsec, second);
	set_ts(&d->ts[WASM_VDSO_BOOTTIME],
	       d->ts[WASM_VDSO_MONOTONIC].sec + tk->monotonic_to_boot.tv_sec,
	       d->ts[WASM_VDSO_MONOTONIC].nsec +
	       ((u64)tk->monotonic_to_boot.tv_nsec << shift), second);
	set_ts(&d->ts[WASM_VDSO_RAW], tk->raw_sec, tk->tkr_raw.xtime_nsec, second);

	set_ts(&d->ts[WASM_VDSO_REALTIME_COARSE], tk->xtime_sec, tk->coarse_nsec,
	       NSEC_PER_SEC);
	set_ts(&d->ts[WASM_VDSO_MONOTONIC_COARSE],
	       tk->xtime_sec + tk->wall_to_monotonic.tv_sec,
	       tk->coarse_nsec + tk->wall_to_monotonic.tv_nsec, NSEC_PER_SEC);
	smp_wmb();
	d->seq++;
}

void update_vsyscall_tz(void)
{
	vdso_data->tz_minuteswest = sys_tz.tz_minuteswest;
	vdso_data->tz_dsttime = sys_tz.tz_dsttime;
}

void vdso_time_update_aux(struct timekeeper *tk)
{
}

void __init wasm_vdso_init(void)
{
	void *image = alloc_pages_exact(VDSO_PAGES * PAGE_SIZE, GFP_KERNEL | __GFP_ZERO);
	int i;

	vvar_page = virt_to_page(&vvar);
	if (!image)
		panic("no memory for the vdso");
	memcpy(image, vdso_image, sizeof(vdso_image));
	for (i = 0; i < VDSO_PAGES; i++)
		vdso_pages[i] = virt_to_page(image + i * PAGE_SIZE);
}

/* with mmap_lock held for writing; the address of the image or an error */
unsigned long wasm_vdso_map(struct mm_struct *mm)
{
	unsigned long len = (1 + VDSO_PAGES) * PAGE_SIZE;
	struct vm_area_struct *vma;
	unsigned long addr;

	addr = get_unmapped_area(NULL, 0, len, 0, 0);
	if (IS_ERR_VALUE(addr))
		return addr;
	vma = _install_special_mapping(mm, addr, PAGE_SIZE,
				       VM_READ | VM_MAYREAD | VM_DONTDUMP,
				       &vvar_mapping);
	if (IS_ERR(vma))
		return PTR_ERR(vma);
	addr += PAGE_SIZE;
	vma = _install_special_mapping(mm, addr, VDSO_PAGES * PAGE_SIZE,
				       VM_READ | VM_EXEC | VM_MAYREAD |
				       VM_MAYWRITE | VM_MAYEXEC, &vdso_mapping);
	if (IS_ERR(vma))
		return PTR_ERR(vma);
	return addr;
}
