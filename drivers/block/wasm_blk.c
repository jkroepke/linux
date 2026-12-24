// SPDX-License-Identifier: GPL-2.0-only
/*
 * Block devices of the host of a WebAssembly kernel.
 *
 * No queue: a bio is one call of the host with the addresses of its pages,
 * and a host that reads its file synchronously has filled them when the
 * call returns. Else the call returns 0 and the host raises the interrupt
 * later; blk_done() then names the request.
 */

#include <linux/bio.h>
#include <linux/blkdev.h>
#include <linux/init.h>
#include <linux/interrupt.h>
#include <linux/module.h>
#include <asm/hostdev.h>

/* a piece of the data; the layout is that of the host */
struct wasm_blk_seg {
	__le64 addr;
	__le32 len;
	__le32 pad;
};

#define WASM_BLK_RO	1

/*
 * blk_open: the size of device @index in sectors of 512 bytes, or a negative
 * errno (no such device). blk_rw: > 0 done, 0 the answer follows, < 0 errno.
 * blk_done: the token of a request that is done now, or -1; its errno in
 * @status.
 */
WASM_HOSTDEV(blk_open) int wasm_host_blk_open(unsigned int index, u32 *flags);
WASM_HOSTDEV(blk_rw) int wasm_host_blk_rw(unsigned int index,
		unsigned int write, unsigned int sector,
		const struct wasm_blk_seg *segs, unsigned int n,
		unsigned int token);
WASM_HOSTDEV(blk_done) int wasm_host_blk_done(int *status);

#define WASM_BLK_DEVS		8
#define WASM_BLK_SEGS	64
#define WASM_BLK_PENDING	64

static int wasm_blk_major;
static struct bio *wasm_blk_pending[WASM_BLK_PENDING];
static DEFINE_SPINLOCK(wasm_blk_lock);

static irqreturn_t wasm_blk_interrupt(int irq, void *data)
{
	int token, status = 0;

	while ((token = wasm_host_blk_done(&status)) >= 0) {
		struct bio *bio = NULL;

		if (token < WASM_BLK_PENDING)
			bio = xchg(&wasm_blk_pending[token], NULL);
		if (!bio)
			continue;
		if (status)
			bio->bi_status = BLK_STS_IOERR;
		bio_endio(bio);
	}
	return IRQ_HANDLED;
}

static void wasm_blk_submit_bio(struct bio *bio)
{
	unsigned int index = bio->bi_bdev->bd_disk->first_minor;
	struct wasm_blk_seg segs[WASM_BLK_SEGS];
	struct bvec_iter iter;
	struct bio_vec bv;
	unsigned int n = 0, token;
	unsigned long flags;
	int r;

	if (!bio_has_data(bio)) {
		/* a flush: the host has what was written */
		bio_endio(bio);
		return;
	}
	/* max_segments keeps a bio below WASM_BLK_SEGS */
	bio_for_each_bvec(bv, bio, iter) {
		segs[n].addr = cpu_to_le64((unsigned long)bvec_virt(&bv));
		segs[n].len = cpu_to_le32(bv.bv_len);
		segs[n].pad = 0;
		n++;
	}

	spin_lock_irqsave(&wasm_blk_lock, flags);
	for (token = 0; token < WASM_BLK_PENDING; token++)
		if (!wasm_blk_pending[token])
			break;
	if (token < WASM_BLK_PENDING)
		wasm_blk_pending[token] = bio;
	spin_unlock_irqrestore(&wasm_blk_lock, flags);
	if (token == WASM_BLK_PENDING) {
		bio_io_error(bio);
		return;
	}

	r = wasm_host_blk_rw(index, op_is_write(bio_op(bio)),
			     bio->bi_iter.bi_sector, segs, n, token);
	if (!r)
		return;
	wasm_blk_pending[token] = NULL;
	if (r < 0)
		bio->bi_status = BLK_STS_IOERR;
	bio_endio(bio);
}

static const struct block_device_operations wasm_blk_fops = {
	.owner = THIS_MODULE,
	.submit_bio = wasm_blk_submit_bio,
};

static int __init wasm_blk_add(unsigned int index, unsigned int sectors,
			       u32 flags)
{
	struct queue_limits lim = {
		.logical_block_size = SECTOR_SIZE,
		.max_hw_sectors = 2048,
		.max_segments = WASM_BLK_SEGS,
		.features = BLK_FEAT_SYNCHRONOUS,
	};
	struct gendisk *disk;
	int err;

	disk = blk_alloc_disk(&lim, NUMA_NO_NODE);
	if (IS_ERR(disk))
		return PTR_ERR(disk);
	disk->major = wasm_blk_major;
	disk->first_minor = index;
	disk->minors = 1;
	disk->fops = &wasm_blk_fops;
	disk->flags |= GENHD_FL_NO_PART;
	snprintf(disk->disk_name, DISK_NAME_LEN, "wblk%u", index);
	set_capacity(disk, sectors);
	set_disk_ro(disk, flags & WASM_BLK_RO);
	err = add_disk(disk);
	if (err)
		put_disk(disk);
	return err;
}

static int __init wasm_blk_init(void)
{
	unsigned int index;
	u32 flags = 0;
	int sectors, err;

	sectors = wasm_host_blk_open(0, &flags);
	if (sectors < 0)
		return -ENODEV;
	wasm_blk_major = register_blkdev(0, "wblk");
	if (wasm_blk_major < 0)
		return wasm_blk_major;
	err = request_irq(WASM_IRQ_BLK, wasm_blk_interrupt, 0, "wblk", NULL);
	if (err)
		return err;
	for (index = 0; index < WASM_BLK_DEVS && sectors >= 0; index++) {
		err = wasm_blk_add(index, sectors, flags);
		if (err)
			return err;
		flags = 0;
		sectors = wasm_host_blk_open(index + 1, &flags);
	}
	return 0;
}
device_initcall(wasm_blk_init);

MODULE_DESCRIPTION("Block devices of the host of a WebAssembly kernel");
MODULE_LICENSE("GPL");
