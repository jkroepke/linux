// SPDX-License-Identifier: GPL-2.0-only
/*
 * tabfs: the file system of a pod whose kernel shares its memory with the
 * host (a WebAssembly kernel).
 *
 * The host writes the indexes of the layers of the image into the memory of
 * the kernel at mount, the top layer first: one entry per file with its
 * name, mode, owner, time, link target and the offset of its data in the
 * blob of the layer. The children of a directory are a range of entries. An
 * index is made once per layer (when it is pulled); nothing is merged for a
 * pod. A directory becomes dentries and inodes when it is first looked into:
 * then the ranges of the layers that have it are merged, with the whiteouts
 * and opaque directories of the OCI image format. From then on it lives in
 * the dentry cache like a directory of ramfs, and every operation on names
 * and attributes is the one of libfs. No call of the host for lookup, stat,
 * readdir, readlink, open, create, rename, unlink, chmod.
 *
 * Only file data crosses. The data of the image is read from the blob into
 * the pages of the page cache, a readahead window per call. A page that was
 * written is written back to a store of the host (by inode and page) and
 * can be reclaimed then; such a page is read from the store again. fsync
 * does nothing: the store of the host lives as long as the kernel.
 */
#include <linux/fs.h>
#include <linux/fs_context.h>
#include <linux/fs_parser.h>
#include <linux/generic-radix-tree.h>
#include <linux/pagemap.h>
#include <linux/writeback.h>
#include <linux/backing-dev.h>
#include <linux/statfs.h>
#include <linux/slab.h>
#include <linux/mm.h>
#include <linux/falloc.h>
#include <linux/interrupt.h>
#include <linux/wait.h>
#include <linux/xarray.h>
#include <linux/rwsem.h>
#include <linux/stringhash.h>
#include <linux/hex.h>
#include <linux/xattr.h>
#include <linux/capability.h>
#include <linux/init.h>
#include <linux/module.h>
#include <linux/seq_file.h>
#include <asm/host.h>
#include <asm/hostdev.h>

#define TABFS_MAGIC	0x54414246	/* "FBAT" in memory: 'F','B','A','T' */
#define TABFS_VERSION	2
#define TABFS_LAYERS	192
#define TABFS_OPAQUE	1	/* flags of a directory: what lower layers have in it is hidden */
#define TABFS_IMPLICIT	2	/* the layer has no entry for it, only files below */
#define TABFS_SEGS	64
#define TABFS_TOKENS	32

struct tabfs_hdr {
	__le32 magic;
	__le32 version;
	__le32 nent;
	__le32 names;		/* offset of the strings, each ends with 0 */
	__le32 total;		/* size of the index */
	__le32 bytes_lo;	/* sum of the file sizes */
	__le32 bytes_hi;
	__le32 size_kb;		/* what statfs reports as the size, KiB; 0: the memory */
	__le32 blob;		/* the blob of the host with the data of the files */
	__le32 pad;
};

struct tabfs_ent {
	__le32 name;		/* offset in the strings */
	__le16 namelen;
	__le16 mode;		/* 0: a whiteout, the name is gone in the layers below */
	__le32 uid;
	__le32 gid;
	__le32 mtime;
	__le32 nlink;		/* dir: flags */
	__le32 a;		/* dir: first child; offsets in the strings: symlink: target, file: caps or 0 */
	__le32 b;		/* dir: number of children; file: offset in the blob, low */
	__le32 c;		/* file: offset in the blob, high */
	__le32 size_lo;
	__le32 size_hi;
	__le32 link;		/* hard links: the first entry of the inode + 1 in all its entries, else 0 */
};

struct tabfs_seg {
	__le64 addr;
	__le32 len;
	__le32 pad;
};

/*
 * tabfs_index: with len 0 the size of the index of layer @layer (0 is the
 * top) of mount @id, else it is copied to @buf; -ENOENT behind the last.
 * tabfs_read: reads blob @blob from the offset into the segments; > 0 done,
 * 0 the answer follows (the interrupt, then tabfs_done gives the token and
 * the errno in @status), < 0 errno.
 * tabfs_store / tabfs_load: one page of an inode to and from the store of
 * the host; load returns 0 when the store does not have the page.
 * tabfs_drop: forgets the pages of an inode from page @from on.
 * These three and tabfs_stores are for a host of before tabfs_put.
 */
WASM_HOSTDEV(tabfs_index) int wasm_host_tabfs_index(u32 id, u32 layer, wasm_ptr_t buf, u32 len);
WASM_HOSTDEV(tabfs_read) int wasm_host_tabfs_read(u32 blob, u32 off_lo, u32 off_hi,
		wasm_ptr_t segs, u32 n, u32 token);
WASM_HOSTDEV(tabfs_done) int wasm_host_tabfs_done(wasm_ptr_t status);
WASM_HOSTDEV(tabfs_store) void wasm_host_tabfs_store(u32 ino, u32 pgoff, wasm_ptr_t page);
WASM_HOSTDEV(tabfs_load) int wasm_host_tabfs_load(u32 ino, u32 pgoff, wasm_ptr_t page);
WASM_HOSTDEV(tabfs_drop) void wasm_host_tabfs_drop(u32 ino, u32 from);
/*
 * tabfs_stores: @n pages of an inode at once (struct tabfs_page); < 0 when
 * the host does not know the call.
 * tabfs_export: the tree of mount @id as it is now, for a host that keeps
 * it (a persistent volume): records of struct tabfs_rec, each followed by
 * its name and the target of a link, padded to 4 bytes.
 */
WASM_HOSTDEV(tabfs_stores) int wasm_host_tabfs_stores(u32 ino, wasm_ptr_t pages, u32 n);
WASM_HOSTDEV(tabfs_export) int wasm_host_tabfs_export(u32 id, wasm_ptr_t buf, u32 len, u32 n);
/*
 * A tree that is larger than one buffer: its entries before the last ones,
 * which go with tabfs_export. Or what kept it from being whole.
 */
WASM_HOSTDEV(tabfs_export_part) int wasm_host_tabfs_export_part(u32 id, wasm_ptr_t buf, u32 len,
		u32 n);
WASM_HOSTDEV(tabfs_export_fail) void wasm_host_tabfs_export_fail(u32 id, int err);

/*
 * The same with the mount, for a host that keeps the pages of a mount in a
 * place of its own (a persistent volume: its file in the storage of the
 * browser); < 0 when the host does not know the call.
 * tabfs_put: @n pages of an inode of mount @id.
 * tabfs_get: fills the pages that the store has, and sets their flag.
 * tabfs_cut: forgets the pages of an inode from page @from on. @blob and
 * the offset say where the file had its data at the mount (0: nowhere): a
 * host that keeps that too knows what is no longer read.
 */
WASM_HOSTDEV(tabfs_put) int wasm_host_tabfs_put(u32 id, u32 ino, wasm_ptr_t pages, u32 n);
WASM_HOSTDEV(tabfs_get) int wasm_host_tabfs_get(u32 id, u32 ino, wasm_ptr_t pages, u32 n);
WASM_HOSTDEV(tabfs_cut) int wasm_host_tabfs_cut(u32 id, u32 ino, u32 from, u32 blob,
		u32 off_lo, u32 off_hi);

struct tabfs_page {
	__le64 addr;
	__le32 pgoff;
	__le32 flag;		/* tabfs_get: 1, the store had the page */
};

struct tabfs_rec {
	__le32 parent;		/* the record of its directory; the root: ~0 */
	__le32 ino;
	__le32 mode;
	__le32 uid;
	__le32 gid;
	__le32 mtime_lo, mtime_hi;
	__le32 blob;		/* a file: where the bytes are that the store does not have */
	__le32 blob_off_lo, blob_off_hi;
	__le32 backed_lo, backed_hi;
	__le32 size_lo, size_hi;
	__le32 namelen;		/* bit 16: the store of the host has pages of it */
	__le32 linklen;
};

struct tabfs_sb {
	u32 index;			/* option: the index of the host */
	u64 size;			/* option: what statfs reports, bytes */
	bool export;			/* option: a sync hands the tree to the host */
	void *exp;			/* export: the part that is on its way (TABFS_EXP_SIZE) */
	struct tabfs_layer {
		void *data;
		size_t size;
		const struct tabfs_ent *ents;
		const char *names;
		u32 nent;
		u32 blob;
		u32 base;	/* of the ids of its hard links */
	} *layers;
	u32 nlayers;
	u32 nent;
	struct mutex lock;		/* directories get their dentries one at a time */
	struct rw_semaphore writes;	/* export: shared by those that change data, see tabfs_export() */
	atomic64_t bytes;		/* sum of the sizes of the files */
	struct xarray links;		/* link id -> inode with several names */
	struct simple_xattr_cache xattrs;	/* of all inodes */
};

struct tabfs_inode {
	u32 blob;
	u64 blob_off;
	u64 backed;		/* bytes of the file that are in the blob */
	struct tabfs_range {	/* a directory: its children in the layers, not dentries yet */
		u32 layer, first, count;
	} *ranges;
	u32 nranges;
	u32 link;
	bool populated;
	bool partial;		/* some of its dentries: there was no memory for the rest */
	bool opaque, implicit;
	bool stored;		/* the store of the host has pages */
	bool own_link;
	struct list_head xattrs;
	struct inode vfs_inode;
};

static struct kmem_cache *tabfs_inode_cachep;
static atomic_t tabfs_next_ino = ATOMIC_INIT(16);

static const struct inode_operations tabfs_dir_iops;
static const struct inode_operations tabfs_file_iops;
static const struct file_operations tabfs_dir_fops;
static const struct file_operations tabfs_file_fops;
static const struct address_space_operations tabfs_aops;

static inline struct tabfs_inode *TABFS_I(struct inode *inode)
{
	return container_of(inode, struct tabfs_inode, vfs_inode);
}

/* ---- reads of the host that answer later ---- */

static DECLARE_WAIT_QUEUE_HEAD(tabfs_wq);
static unsigned long tabfs_busy, tabfs_ready;
static int tabfs_status[TABFS_TOKENS];
static bool tabfs_irq;

static irqreturn_t tabfs_interrupt(int irq, void *data)
{
	int token, status = 0;

	while ((token = wasm_host_tabfs_done(WASM_PTR(&status))) >= 0) {
		if (token >= TABFS_TOKENS)
			continue;
		tabfs_status[token] = status;
		set_bit(token, &tabfs_ready);
	}
	wake_up_all(&tabfs_wq);
	return IRQ_HANDLED;
}

static int tabfs_host_read(u32 blob, u64 off, struct tabfs_seg *segs, u32 n)
{
	unsigned int token;
	int r;

	for (;;) {
		token = find_first_zero_bit(&tabfs_busy, TABFS_TOKENS);
		if (token < TABFS_TOKENS && !test_and_set_bit(token, &tabfs_busy))
			break;
		wait_event(tabfs_wq, tabfs_busy != ~0UL >> (BITS_PER_LONG - TABFS_TOKENS));
	}
	clear_bit(token, &tabfs_ready);
	r = wasm_host_tabfs_read(blob, (u32)off, (u32)(off >> 32), WASM_PTR(segs), n, token);
	if (!r) {
		wait_event(tabfs_wq, test_bit_acquire(token, &tabfs_ready));
		r = tabfs_status[token] ? -EIO : 1;
	}
	clear_bit(token, &tabfs_busy);
	wake_up_all(&tabfs_wq);
	return r < 0 ? -EIO : 0;
}

/* ---- data ---- */

/* a host of before tabfs_put, tabfs_get and tabfs_cut: it has one store for all mounts */
static bool tabfs_old_host;

/* the pages that the store of the host has of an inode: filled, and their bit set in @have */
static void tabfs_load(struct inode *inode, struct folio **folios, unsigned int n, unsigned long *have)
{
	struct tabfs_sb *sbi = inode->i_sb->s_fs_info;
	struct tabfs_page pages[TABFS_SEGS];
	unsigned int i;

	bitmap_zero(have, TABFS_SEGS);
	if (!tabfs_old_host) {
		for (i = 0; i < n; i++) {
			pages[i].addr = cpu_to_le64((unsigned long)folio_address(folios[i]));
			pages[i].pgoff = cpu_to_le32(folios[i]->index);
			pages[i].flag = 0;
		}
		if (wasm_host_tabfs_get(sbi->index, inode->i_ino, WASM_PTR(pages), n) >= 0) {
			for (i = 0; i < n; i++)
				if (pages[i].flag)
					__set_bit(i, have);
			return;
		}
		tabfs_old_host = true;
	}
	for (i = 0; i < n; i++)
		if (wasm_host_tabfs_load(inode->i_ino, folios[i]->index,
					 WASM_PTR(folio_address(folios[i]))) > 0)
			__set_bit(i, have);
}

static void tabfs_forget(struct inode *inode, u32 from)
{
	struct tabfs_sb *sbi = inode->i_sb->s_fs_info;
	struct tabfs_inode *ti = TABFS_I(inode);

	if (!tabfs_old_host &&
	    wasm_host_tabfs_cut(sbi->index, inode->i_ino, from, ti->blob, (u32)ti->blob_off,
				(u32)(ti->blob_off >> 32)) >= 0)
		return;
	wasm_host_tabfs_drop(inode->i_ino, from);
}

/*
 * Fills the pages of a file, which are locked and follow each other: from
 * the store of the host what was written back, the rest from the blob, a
 * run of pages per call, and zeroes behind the end.
 */
static int tabfs_fill_pages(struct inode *inode, struct folio **folios, unsigned int n)
{
	struct tabfs_inode *ti = TABFS_I(inode);
	struct tabfs_seg segs[TABFS_SEGS];
	DECLARE_BITMAP(have, TABFS_SEGS);
	u64 backed = READ_ONCE(ti->backed);
	unsigned int nsegs = 0, i;
	loff_t start = 0;
	int err = 0;

	if (ti->stored)
		tabfs_load(inode, folios, n, have);
	else
		bitmap_zero(have, TABFS_SEGS);
	for (i = 0; i <= n; i++) {
		size_t len = 0;

		if (i < n && !test_bit(i, have)) {
			void *addr = folio_address(folios[i]);
			loff_t pos = folio_pos(folios[i]);

			if (pos < backed)
				len = min_t(u64, PAGE_SIZE, backed - pos);
			if (len < PAGE_SIZE)
				memset(addr + len, 0, PAGE_SIZE - len);
			if (len) {
				if (!nsegs)
					start = pos;
				segs[nsegs].addr = cpu_to_le64((unsigned long)addr);
				segs[nsegs].len = cpu_to_le32(len);
				segs[nsegs].pad = 0;
				nsegs++;
			}
		}
		/* the run ends at a page that the blob does not have, or at the end of the file */
		if (nsegs && len < PAGE_SIZE) {
			int e = tabfs_host_read(ti->blob, ti->blob_off + start, segs, nsegs);

			if (e)
				err = e;
			nsegs = 0;
		}
	}
	return err;
}

static int tabfs_fill(struct inode *inode, struct folio *folio)
{
	int err = tabfs_fill_pages(inode, &folio, 1);

	if (!err)
		folio_mark_uptodate(folio);
	return err;
}

static int tabfs_read_folio(struct file *file, struct folio *folio)
{
	int err = tabfs_fill(folio->mapping->host, folio);

	folio_unlock(folio);
	return err;
}

static void tabfs_readahead(struct readahead_control *rac)
{
	struct inode *inode = rac->mapping->host;
	struct folio *folio;

	for (;;) {
		struct folio *batch[TABFS_SEGS];
		unsigned int n = 0, i;
		int err;

		while (n < TABFS_SEGS && (folio = readahead_folio(rac)))
			batch[n++] = folio;
		if (!n)
			break;
		err = tabfs_fill_pages(inode, batch, n);
		for (i = 0; i < n; i++) {
			if (!err)
				folio_mark_uptodate(batch[i]);
			folio_unlock(batch[i]);
		}
	}
}

/*
 * A program may have written behind the end of the file through a mapping, up
 * to the end of the page. These bytes do not count when the file grows. Nor do
 * those that the last page has on the disk of a volume: here they are behind
 * the end of what the blob has, but the next mount knows only the new size. So
 * that page is written again.
 */
static int tabfs_zero_tail(struct inode *inode)
{
	struct tabfs_sb *sbi = inode->i_sb->s_fs_info;
	struct tabfs_inode *ti = TABFS_I(inode);
	loff_t size = i_size_read(inode);
	bool saved = sbi->export && ti->blob && ti->backed > (size & PAGE_MASK);
	struct folio *folio;

	if (!(size & ~PAGE_MASK))
		return 0;
	if (saved) {
		folio = read_mapping_folio(inode->i_mapping, size >> PAGE_SHIFT, NULL);
		if (IS_ERR(folio))
			return PTR_ERR(folio);
		folio_lock(folio);
	} else {
		folio = filemap_lock_folio(inode->i_mapping, size >> PAGE_SHIFT);
		if (IS_ERR(folio))
			return 0;
	}
	if (folio->mapping) {
		folio_zero_segment(folio, size & ~PAGE_MASK, PAGE_SIZE);
		if (saved)
			folio_mark_dirty(folio);
	}
	folio_unlock(folio);
	folio_put(folio);
	return 0;
}

static int tabfs_write_begin(const struct kiocb *iocb, struct address_space *mapping,
			     loff_t pos, unsigned int len, struct folio **foliop,
			     void **fsdata)
{
	struct folio *folio;

	if (pos > i_size_read(mapping->host)) {
		int err = tabfs_zero_tail(mapping->host);

		if (err)
			return err;
	}
	folio = __filemap_get_folio(mapping, pos >> PAGE_SHIFT, FGP_WRITEBEGIN,
				    mapping_gfp_mask(mapping));
	if (IS_ERR(folio))
		return PTR_ERR(folio);
	if (!folio_test_uptodate(folio) && len != folio_size(folio)) {
		int err = tabfs_fill(mapping->host, folio);

		if (err) {
			folio_unlock(folio);
			folio_put(folio);
			return err;
		}
	}
	*foliop = folio;
	return 0;
}

static int tabfs_write_end(const struct kiocb *iocb, struct address_space *mapping,
			   loff_t pos, unsigned int len, unsigned int copied,
			   struct folio *folio, void *fsdata)
{
	struct inode *inode = mapping->host;
	struct tabfs_sb *sbi = inode->i_sb->s_fs_info;

	if (!folio_test_uptodate(folio)) {
		if (copied < len) {
			folio_unlock(folio);
			folio_put(folio);
			return 0;
		}
		folio_mark_uptodate(folio);
	}
	if (pos + copied > i_size_read(inode)) {
		atomic64_add(pos + copied - i_size_read(inode), &sbi->bytes);
		i_size_write(inode, pos + copied);
	}
	folio_mark_dirty(folio);
	folio_unlock(folio);
	folio_put(folio);
	return copied;
}

static int tabfs_writepages(struct address_space *mapping, struct writeback_control *wbc)
{
	struct inode *inode = mapping->host;
	struct tabfs_sb *sbi = inode->i_sb->s_fs_info;
	struct folio *folio = NULL;
	int err = 0;

	struct folio *batch[TABFS_SEGS];
	struct tabfs_page pages[TABFS_SEGS];
	unsigned int n = 0, i;

	/* the pages of a batch stay locked until the host has them */
	for (;;) {
		folio = writeback_iter(mapping, wbc, folio, &err);
		if (folio) {
			loff_t left = i_size_read(inode) - folio_pos(folio);

			TABFS_I(inode)->stored = true;
			/* what a mapping wrote behind the end does not go to the store */
			if (left > 0 && left < PAGE_SIZE)
				folio_zero_segment(folio, left, PAGE_SIZE);
			pages[n].addr = cpu_to_le64((unsigned long)folio_address(folio));
			pages[n].pgoff = cpu_to_le32(folio->index);
			pages[n].flag = 0;
			folio_start_writeback(folio);
			batch[n++] = folio;
		}
		if (n == TABFS_SEGS || (!folio && n)) {
			if (!tabfs_old_host &&
			    wasm_host_tabfs_put(sbi->index, inode->i_ino, WASM_PTR(pages), n) < 0)
				tabfs_old_host = true;
			if (tabfs_old_host &&
			    wasm_host_tabfs_stores(inode->i_ino, WASM_PTR(pages), n) < 0)
				for (i = 0; i < n; i++)
					wasm_host_tabfs_store(inode->i_ino, le32_to_cpu(pages[i].pgoff),
							      (wasm_ptr_t)le64_to_cpu(pages[i].addr));
			for (i = 0; i < n; i++) {
				folio_unlock(batch[i]);
				folio_end_writeback(batch[i]);
			}
			n = 0;
		}
		if (!folio)
			break;
	}
	return err;
}

static const struct address_space_operations tabfs_aops = {
	.read_folio	= tabfs_read_folio,
	.readahead	= tabfs_readahead,
	.write_begin	= tabfs_write_begin,
	.write_end	= tabfs_write_end,
	.writepages	= tabfs_writepages,
	.dirty_folio	= filemap_dirty_folio,
	.migrate_folio	= filemap_migrate_folio,
};

/* O_DIRECT is taken and goes through the page cache: the "disk" is memory of the host */
static int tabfs_open(struct inode *inode, struct file *file)
{
	file->f_mode |= FMODE_CAN_ODIRECT;
	return generic_file_open(inode, file);
}

static ssize_t tabfs_read_iter(struct kiocb *iocb, struct iov_iter *to)
{
	iocb->ki_flags &= ~IOCB_DIRECT;
	return generic_file_read_iter(iocb, to);
}

/*
 * The data of a volume stays as it is while its tree goes to the host. Taken
 * after the lock of the file, always: a truncate has that one already.
 */
static void tabfs_start_change(struct tabfs_sb *sbi)
{
	if (sbi->export)
		down_read(&sbi->writes);
}

static void tabfs_end_change(struct tabfs_sb *sbi)
{
	if (sbi->export)
		up_read(&sbi->writes);
}

static ssize_t tabfs_write_iter(struct kiocb *iocb, struct iov_iter *from)
{
	struct inode *inode = file_inode(iocb->ki_filp);
	struct tabfs_sb *sbi = inode->i_sb->s_fs_info;
	ssize_t ret;

	iocb->ki_flags &= ~IOCB_DIRECT;
	inode_lock(inode);
	ret = generic_write_checks(iocb, from);
	if (ret > 0) {
		tabfs_start_change(sbi);
		ret = __generic_file_write_iter(iocb, from);
		tabfs_end_change(sbi);
	}
	inode_unlock(inode);
	if (ret > 0)
		ret = generic_write_sync(iocb, ret);
	return ret;
}

static int tabfs_set_size(struct inode *inode, loff_t size)
{
	struct tabfs_sb *sbi = inode->i_sb->s_fs_info;
	struct tabfs_inode *ti = TABFS_I(inode);
	loff_t old = i_size_read(inode);
	int err = 0;

	if (size == old)
		return 0;
	tabfs_start_change(sbi);
	if (size > old) {
		err = tabfs_zero_tail(inode);
		if (err)
			goto done;
	}
	/* first, so that a read of another CPU does not bring back what is cut off */
	if (ti->backed > size)
		WRITE_ONCE(ti->backed, size);
	truncate_setsize(inode, size);
	atomic64_add(size - old, &sbi->bytes);
	if (size > old)
		goto done;
	/*
	 * The host still has the bytes behind the new end in the last page: in
	 * its store, or in the blob of a volume, whose next mount knows only the
	 * size of the file. So that page is written again, with zeroes there.
	 */
	if ((size & ~PAGE_MASK) && (ti->stored || (sbi->export && ti->blob))) {
		struct folio *folio = read_mapping_folio(inode->i_mapping, size >> PAGE_SHIFT, NULL);

		if (!IS_ERR(folio)) {
			folio_lock(folio);
			if (folio->mapping) {
				folio_zero_segment(folio, size & ~PAGE_MASK, PAGE_SIZE);
				folio_mark_dirty(folio);
			}
			folio_unlock(folio);
			folio_put(folio);
		}
	}
	if (ti->stored)
		tabfs_forget(inode, DIV_ROUND_UP(size, PAGE_SIZE));
done:
	tabfs_end_change(sbi);
	return err;
}

static int tabfs_setattr(struct mnt_idmap *idmap, struct dentry *dentry, struct iattr *iattr)
{
	struct inode *inode = d_inode(dentry);
	int err;

	err = setattr_prepare(idmap, dentry, iattr);
	if (err)
		return err;
	if ((iattr->ia_valid & ATTR_SIZE) && S_ISREG(inode->i_mode)) {
		bool other = iattr->ia_size != i_size_read(inode);

		err = tabfs_set_size(inode, iattr->ia_size);
		if (err)
			return err;
		if (other)
			inode_set_mtime_to_ts(inode, inode_set_ctime_current(inode));
	}
	setattr_copy(idmap, inode, iattr);
	return 0;
}

/*
 * simple_getattr() does not know mounts that map the owners. And a file of
 * the image has its blocks also when it is not in memory, as du expects it,
 * and so has one whose pages went to the store of the host: tar -S takes a file
 * without blocks for one that is only a hole.
 */
static int tabfs_getattr(struct mnt_idmap *idmap, const struct path *path,
			 struct kstat *stat, u32 request_mask, unsigned int query_flags)
{
	struct inode *inode = d_inode(path->dentry);
	struct tabfs_inode *ti = TABFS_I(inode);
	u64 pages = DIV_ROUND_UP_ULL(ti->stored ? i_size_read(inode) : READ_ONCE(ti->backed), PAGE_SIZE);

	generic_fillattr(idmap, request_mask, inode, stat);
	stat->blocks = max_t(u64, inode->i_mapping->nrpages, pages) << (PAGE_SHIFT - 9);
	return 0;
}

static long tabfs_fallocate(struct file *file, int mode, loff_t offset, loff_t len)
{
	struct inode *inode = file_inode(file);
	int err = 0;

	/* there are no blocks to reserve: only the size can change */
	if (mode & ~FALLOC_FL_KEEP_SIZE)
		return -EOPNOTSUPP;
	inode_lock(inode);
	if (!(mode & FALLOC_FL_KEEP_SIZE) && offset + len > i_size_read(inode)) {
		err = inode_newsize_ok(inode, offset + len);
		if (!err)
			err = file_modified(file);
		if (!err)
			err = tabfs_set_size(inode, offset + len);
		if (!err)
			inode_set_mtime_to_ts(inode, inode_set_ctime_current(inode));
	}
	inode_unlock(inode);
	return err;
}

static const struct file_operations tabfs_file_fops = {
	.open		= tabfs_open,
	.read_iter	= tabfs_read_iter,
	.write_iter	= tabfs_write_iter,
	.mmap_prepare	= generic_file_mmap_prepare,
	.fsync		= noop_fsync,
	.splice_read	= filemap_splice_read,
	.splice_write	= iter_file_splice_write,
	.llseek		= generic_file_llseek,
	.fallocate	= tabfs_fallocate,
};

/* ---- extended attributes ---- */

/*
 * They live in the memory of the kernel, like those of tmpfs. Of the image
 * there is only one, the capabilities of a file, which its index has in hex.
 * A volume that the host keeps has none: they would be gone in the next pod.
 */
static int tabfs_xattr_get(const struct xattr_handler *handler, struct dentry *unused,
			   struct inode *inode, const char *name, void *value, size_t size)
{
	struct tabfs_sb *sbi = inode->i_sb->s_fs_info;

	return simple_xattr_get(&sbi->xattrs, &TABFS_I(inode)->xattrs,
				xattr_full_name(handler, name), value, size);
}

static int tabfs_set_xattr(struct inode *inode, const char *name, const void *value,
			   size_t size, int flags)
{
	struct tabfs_sb *sbi = inode->i_sb->s_fs_info;
	struct simple_xattr *old;

	old = simple_xattr_set(&sbi->xattrs, &TABFS_I(inode)->xattrs, name, value, size, flags);
	if (IS_ERR(old))
		return PTR_ERR(old);
	simple_xattr_free_rcu(old);
	return 0;
}

static int tabfs_xattr_set(const struct xattr_handler *handler, struct mnt_idmap *idmap,
			   struct dentry *unused, struct inode *inode, const char *name,
			   const void *value, size_t size, int flags)
{
	int err = tabfs_set_xattr(inode, xattr_full_name(handler, name), value, size, flags);

	if (!err)
		inode_set_ctime_current(inode);
	return err;
}

static ssize_t tabfs_listxattr(struct dentry *dentry, char *buffer, size_t size)
{
	struct inode *inode = d_inode(dentry);

	return simple_xattr_list(inode, &TABFS_I(inode)->xattrs, buffer, size);
}

static int tabfs_image_caps(struct inode *inode, const char *hex)
{
	u8 caps[XATTR_CAPS_SZ];
	size_t len = strlen(hex) / 2;

	/* what cannot be capabilities is left out */
	if (len > sizeof(caps) || hex2bin(caps, hex, len))
		return 0;
	return tabfs_set_xattr(inode, XATTR_NAME_CAPS, caps, len, 0);
}

#define TABFS_XATTR(space, start)					\
static const struct xattr_handler tabfs_##space##_xattrs = {		\
	.prefix	= start,						\
	.get	= tabfs_xattr_get,					\
	.set	= tabfs_xattr_set,					\
}
TABFS_XATTR(security, XATTR_SECURITY_PREFIX);
TABFS_XATTR(trusted, XATTR_TRUSTED_PREFIX);
TABFS_XATTR(user, XATTR_USER_PREFIX);

static const struct xattr_handler * const tabfs_xattrs[] = {
	&tabfs_security_xattrs, &tabfs_trusted_xattrs, &tabfs_user_xattrs, NULL
};

static const struct inode_operations tabfs_file_iops = {
	.setattr	= tabfs_setattr,
	.getattr	= tabfs_getattr,
	.listxattr	= tabfs_listxattr,
};

static const struct inode_operations tabfs_special_iops = {
	.setattr	= tabfs_setattr,
	.getattr	= tabfs_getattr,
	.listxattr	= tabfs_listxattr,
};

static const struct inode_operations tabfs_symlink_iops = {
	.get_link	= simple_get_link,
	.setattr	= tabfs_setattr,
	.getattr	= tabfs_getattr,
	.listxattr	= tabfs_listxattr,
};

/* ---- inodes ---- */

static struct inode *tabfs_new_inode(struct mnt_idmap *idmap, struct super_block *sb,
				     const struct inode *dir, umode_t mode, dev_t dev)
{
	struct inode *inode = new_inode(sb);

	if (!inode)
		return NULL;
	inode->i_ino = atomic_inc_return(&tabfs_next_ino);
	/* writeback only knows inodes that are hashed */
	insert_inode_hash(inode);
	inode_init_owner(idmap, inode, dir, mode);
	inode->i_mapping->a_ops = &tabfs_aops;
	mapping_set_gfp_mask(inode->i_mapping, GFP_HIGHUSER);
	simple_inode_init_ts(inode);
	TABFS_I(inode)->populated = true;
	switch (mode & S_IFMT) {
	default:
		inode->i_op = &tabfs_special_iops;
		init_special_inode(inode, mode, dev);
		break;
	case S_IFREG:
		inode->i_op = &tabfs_file_iops;
		inode->i_fop = &tabfs_file_fops;
		break;
	case S_IFDIR:
		inode->i_op = &tabfs_dir_iops;
		inode->i_fop = &tabfs_dir_fops;
		inc_nlink(inode);
		break;
	case S_IFLNK:
		inode->i_op = &tabfs_symlink_iops;
		break;
	}
	return inode;
}

static void tabfs_attrs(struct inode *inode, const struct tabfs_ent *e)
{
	struct timespec64 ts = { .tv_sec = le32_to_cpu(e->mtime) };

	inode->i_mode = le16_to_cpu(e->mode);
	i_uid_write(inode, le32_to_cpu(e->uid));
	i_gid_write(inode, le32_to_cpu(e->gid));
	inode_set_atime_to_ts(inode, ts);
	inode_set_mtime_to_ts(inode, ts);
	inode_set_ctime_to_ts(inode, ts);
}

/* a directory is in one more layer below */
static void tabfs_add_range(struct tabfs_inode *ti, u32 layer, const struct tabfs_ent *e)
{
	u32 flags = le32_to_cpu(e->nlink);

	if (!ti->ranges)
		return;
	/* also of an opaque one: only what is in it is hidden */
	if (ti->implicit && !(flags & TABFS_IMPLICIT)) {
		tabfs_attrs(&ti->vfs_inode, e);
		ti->implicit = false;
	}
	/* the last: after an error, tabfs_populate() comes here again with the same layers */
	if (ti->opaque || (ti->nranges && ti->ranges[ti->nranges - 1].layer >= layer))
		return;
	if (le32_to_cpu(e->b)) {
		ti->ranges[ti->nranges].layer = layer;
		ti->ranges[ti->nranges].first = le32_to_cpu(e->a);
		ti->ranges[ti->nranges].count = le32_to_cpu(e->b);
		ti->nranges++;
	}
	if (flags & TABFS_OPAQUE)
		ti->opaque = true;
}

/* a layer deleted the directory, or has something else there: the ones below do not count */
static void tabfs_end_ranges(struct tabfs_inode *ti)
{
	ti->opaque = true;
	ti->implicit = false;
}

/* the inode of an entry of the index of a layer */
static struct inode *tabfs_iget(struct super_block *sb, u32 layer, u32 idx)
{
	struct tabfs_sb *sbi = sb->s_fs_info;
	const struct tabfs_layer *l = &sbi->layers[layer];
	const struct tabfs_ent *e = &l->ents[idx];
	u32 link = le32_to_cpu(e->link);
	umode_t mode = le16_to_cpu(e->mode);
	struct tabfs_inode *ti;
	struct inode *inode;

	if (link) {
		link += l->base;
		inode = xa_load(&sbi->links, link);
		if (inode && igrab(inode))
			return inode;
	}
	inode = tabfs_new_inode(&nop_mnt_idmap, sb, NULL, mode, 0);
	if (!inode)
		return NULL;
	ti = TABFS_I(inode);
	tabfs_attrs(inode, e);
	switch (mode & S_IFMT) {
	case S_IFREG:
		set_nlink(inode, max_t(u32, le32_to_cpu(e->nlink), 1));
		ti->blob = l->blob;
		ti->blob_off = le32_to_cpu(e->b) | (u64)le32_to_cpu(e->c) << 32;
		ti->backed = le32_to_cpu(e->size_lo) | (u64)le32_to_cpu(e->size_hi) << 32;
		inode->i_size = ti->backed;
		if (e->a && tabfs_image_caps(inode, l->names + le32_to_cpu(e->a))) {
			iput(inode);
			return NULL;
		}
		break;
	case S_IFDIR:
		/* the links of a directory are known when it has its dentries: 1 as long as they are not */
		set_nlink(inode, 1);
		ti->ranges = kmalloc_array(sbi->nlayers - layer, sizeof(*ti->ranges), GFP_KERNEL);
		if (!ti->ranges) {
			iput(inode);
			return NULL;
		}
		/*
		 * Also without children here: the layers below may add some, and
		 * a lookup of another CPU waits for them at the lock.
		 */
		ti->populated = false;
		ti->implicit = true;
		tabfs_add_range(ti, layer, e);
		ti->implicit = le32_to_cpu(e->nlink) & TABFS_IMPLICIT;
		break;
	case S_IFLNK:
		inode->i_link = (char *)l->names + le32_to_cpu(e->a);
		inode->i_size = le32_to_cpu(e->size_lo);
		break;
	}
	if (link) {
		/*
		 * The inode stays as long as it has a name: the next of its names
		 * that is looked at must find what the pod changed through another,
		 * also when that one is gone by then.
		 */
		ti->link = link;
		if (!xa_err(xa_store(&sbi->links, link, inode, GFP_KERNEL)))
			ihold(inode);
		else
			ti->link = 0;
	}
	return inode;
}

/* the last name of an inode of the image with several names is gone */
static void tabfs_unpin(struct inode *inode)
{
	struct tabfs_sb *sbi = inode->i_sb->s_fs_info;
	struct tabfs_inode *ti = TABFS_I(inode);

	if (!ti->link || inode->i_nlink)
		return;
	if (xa_erase(&sbi->links, ti->link) == inode) {
		ti->link = 0;
		iput(inode);
	}
}

struct tabfs_wh {
	const char *name;
	u32 len, range;
};

/*
 * The children of a directory become dentries: what its layers have, the
 * upper before the lower. A name that an upper layer has or deleted hides
 * the ones below; a directory in several layers gets the ranges of all, down
 * to a layer that deleted it.
 */
static int tabfs_populate(struct inode *dir, struct dentry *parent)
{
	struct tabfs_sb *sbi = dir->i_sb->s_fs_info;
	struct tabfs_inode *ti = TABFS_I(dir);
	struct tabfs_wh *wh = NULL;
	u32 r, i, nwh = 0, cap = 0;
	int err = 0;

	/* with the dentries that another CPU made */
	if (smp_load_acquire(&ti->populated))
		return 0;
	mutex_lock(&sbi->lock);
	for (r = 0; !ti->populated && r < ti->nranges && !err; r++) {
		const struct tabfs_layer *l = &sbi->layers[ti->ranges[r].layer];

		for (i = ti->ranges[r].first; i < ti->ranges[r].first + ti->ranges[r].count; i++) {
			const struct tabfs_ent *e = &l->ents[i];
			struct qstr q = QSTR_INIT(l->names + le32_to_cpu(e->name), le16_to_cpu(e->namelen));
			umode_t mode = le16_to_cpu(e->mode);
			struct dentry *dentry;
			struct inode *inode;
			u32 w;

			if (r || ti->partial) {
				for (w = 0; w < nwh; w++)
					if (wh[w].range < r && wh[w].len == q.len && !memcmp(wh[w].name, q.name, q.len))
						break;
				if (w < nwh)
					continue;
				q.hash = full_name_hash(parent, q.name, q.len);
				dentry = d_lookup(parent, &q);
				if (dentry) {
					if (d_is_dir(dentry) && S_ISDIR(mode))
						tabfs_add_range(TABFS_I(d_inode(dentry)), ti->ranges[r].layer, e);
					else if (d_is_dir(dentry))
						tabfs_end_ranges(TABFS_I(d_inode(dentry)));
					dput(dentry);
					continue;
				}
			}
			if (!mode) {
				if (nwh == cap) {
					struct tabfs_wh *more = krealloc_array(wh, cap ? cap * 2 : 64, sizeof(*wh), GFP_KERNEL);

					if (!more) {
						err = -ENOMEM;
						break;
					}
					wh = more;
					cap = cap ? cap * 2 : 64;
				}
				wh[nwh].name = q.name;
				wh[nwh].len = q.len;
				wh[nwh++].range = r;
				continue;
			}
			inode = tabfs_iget(dir->i_sb, ti->ranges[r].layer, i);
			if (!inode) {
				err = -ENOMEM;
				break;
			}
			dentry = d_alloc_name(parent, q.name);
			if (!dentry) {
				iput(inode);
				err = -ENOMEM;
				break;
			}
			d_make_persistent(dentry, inode);
			dput(dentry);
			if (S_ISDIR(mode))
				inc_nlink(dir);
		}
	}
	if (err) {
		ti->partial = true;
	} else if (!ti->populated) {
		/* the one of "." */
		inc_nlink(dir);
		ti->nranges = 0;
		smp_store_release(&ti->populated, true);
	}
	mutex_unlock(&sbi->lock);
	kfree(wh);
	return err;
}

static struct dentry *tabfs_lookup(struct inode *dir, struct dentry *dentry, unsigned int flags)
{
	struct tabfs_inode *ti = TABFS_I(dir);

	if (ti->ranges) {
		struct dentry *found;
		int err = tabfs_populate(dir, dentry->d_parent);

		if (err)
			return ERR_PTR(err);
		/* this lookup may have begun before the directory had its dentries */
		found = d_lookup(dentry->d_parent, &dentry->d_name);
		if (found)
			return found;
	}
	return simple_lookup(dir, dentry, flags);
}

static int tabfs_readdir(struct file *file, struct dir_context *ctx)
{
	int err = tabfs_populate(file_inode(file), file->f_path.dentry);

	return err ? err : dcache_readdir(file, ctx);
}

static int tabfs_mknod(struct mnt_idmap *idmap, struct inode *dir, struct dentry *dentry,
		       umode_t mode, dev_t dev)
{
	struct inode *inode = tabfs_new_inode(idmap, dir->i_sb, dir, mode, dev);

	if (!inode)
		return -ENOSPC;
	d_make_persistent(dentry, inode);
	inode_set_mtime_to_ts(dir, inode_set_ctime_current(dir));
	return 0;
}

static struct dentry *tabfs_mkdir(struct mnt_idmap *idmap, struct inode *dir,
				  struct dentry *dentry, umode_t mode)
{
	int err = tabfs_mknod(idmap, dir, dentry, mode | S_IFDIR, 0);

	if (!err)
		inc_nlink(dir);
	return ERR_PTR(err);
}

static int tabfs_create(struct mnt_idmap *idmap, struct inode *dir, struct dentry *dentry,
			umode_t mode)
{
	return tabfs_mknod(idmap, dir, dentry, mode | S_IFREG, 0);
}

static int tabfs_symlink(struct mnt_idmap *idmap, struct inode *dir, struct dentry *dentry,
			 const char *symname)
{
	struct inode *inode;
	char *link = kstrdup(symname, GFP_KERNEL);

	if (!link)
		return -ENOMEM;
	inode = tabfs_new_inode(idmap, dir->i_sb, dir, S_IFLNK | 0777, 0);
	if (!inode) {
		kfree(link);
		return -ENOSPC;
	}
	inode->i_link = link;
	inode->i_size = strlen(link);
	TABFS_I(inode)->own_link = true;
	d_make_persistent(dentry, inode);
	inode_set_mtime_to_ts(dir, inode_set_ctime_current(dir));
	return 0;
}

static int tabfs_tmpfile(struct mnt_idmap *idmap, struct inode *dir, struct file *file,
			 umode_t mode)
{
	struct inode *inode = tabfs_new_inode(idmap, dir->i_sb, dir, mode, 0);

	if (!inode)
		return -ENOSPC;
	d_tmpfile(file, inode);
	return finish_open_simple(file, 0);
}

static int tabfs_rmdir(struct inode *dir, struct dentry *dentry)
{
	int err = tabfs_populate(d_inode(dentry), dentry);

	return err ? err : simple_rmdir(dir, dentry);
}

static int tabfs_unlink(struct inode *dir, struct dentry *dentry)
{
	struct inode *inode = d_inode(dentry);
	int err;

	ihold(inode);
	err = simple_unlink(dir, dentry);
	if (!err)
		tabfs_unpin(inode);
	iput(inode);
	return err;
}

static int tabfs_rename(struct mnt_idmap *idmap, struct inode *old_dir,
			struct dentry *old_dentry, struct inode *new_dir,
			struct dentry *new_dentry, unsigned int flags)
{
	struct inode *target = d_really_is_positive(new_dentry) && !(flags & RENAME_EXCHANGE) ?
		d_inode(new_dentry) : NULL;
	int err;

	if (target && d_is_dir(new_dentry)) {
		err = tabfs_populate(target, new_dentry);
		if (err)
			return err;
	}
	if (target)
		ihold(target);
	err = simple_rename(idmap, old_dir, old_dentry, new_dir, new_dentry, flags);
	if (target) {
		if (!err)
			tabfs_unpin(target);
		iput(target);
	}
	return err;
}

static const struct inode_operations tabfs_dir_iops = {
	.create		= tabfs_create,
	.lookup		= tabfs_lookup,
	.link		= simple_link,
	.unlink		= tabfs_unlink,
	.symlink	= tabfs_symlink,
	.mkdir		= tabfs_mkdir,
	.rmdir		= tabfs_rmdir,
	.mknod		= tabfs_mknod,
	.rename		= tabfs_rename,
	.tmpfile	= tabfs_tmpfile,
	.setattr	= tabfs_setattr,
	.getattr	= tabfs_getattr,
	.listxattr	= tabfs_listxattr,
};

static const struct file_operations tabfs_dir_fops = {
	.open		= dcache_dir_open,
	.release	= dcache_dir_close,
	.llseek		= dcache_dir_lseek,
	.read		= generic_read_dir,
	.iterate_shared	= tabfs_readdir,
	.fsync		= noop_fsync,
};

/* ---- the super block ---- */

static struct inode *tabfs_alloc_inode(struct super_block *sb)
{
	struct tabfs_inode *ti = alloc_inode_sb(sb, tabfs_inode_cachep, GFP_KERNEL);

	if (!ti)
		return NULL;
	ti->blob = 0;
	ti->blob_off = 0;
	ti->backed = 0;
	ti->ranges = NULL;
	ti->nranges = ti->link = 0;
	ti->populated = ti->partial = ti->stored = ti->own_link = false;
	ti->opaque = ti->implicit = false;
	INIT_LIST_HEAD_RCU(&ti->xattrs);
	return &ti->vfs_inode;
}

static void tabfs_free_inode(struct inode *inode)
{
	if (TABFS_I(inode)->own_link)
		kfree(inode->i_link);
	kfree(TABFS_I(inode)->ranges);
	kmem_cache_free(tabfs_inode_cachep, TABFS_I(inode));
}

static void tabfs_evict_inode(struct inode *inode)
{
	struct tabfs_sb *sbi = inode->i_sb->s_fs_info;
	struct tabfs_inode *ti = TABFS_I(inode);

	truncate_inode_pages_final(&inode->i_data);
	simple_xattrs_free(&sbi->xattrs, &ti->xattrs, NULL);
	clear_inode(inode);
	/*
	 * Also for a file of a volume that was never written: the host keeps
	 * what the blob has of it for as long as it can be read.
	 */
	if (ti->stored || (sbi->export && ti->blob))
		tabfs_forget(inode, 0);
	if (S_ISREG(inode->i_mode) && !inode->i_nlink)
		atomic64_sub(inode->i_size, &sbi->bytes);
	if (ti->link)
		xa_cmpxchg(&sbi->links, ti->link, inode, NULL, GFP_KERNEL);
}

/* ---- the tree for the host ---- */

/*
 * It goes to the host in parts of this size, and the list of its dentries is
 * in small pieces too: the memory of a pod in use has no large block, and a
 * volume that cannot be handed over is not saved. The buffer is there from the
 * mount on: a sync comes every few seconds, and must not end a program for
 * the lack of a larger block. The longest record has a name and a path.
 */
#define TABFS_EXP_SIZE	SZ_8K

struct tabfs_exp {
	void *buf;
	u32 len, n;		/* what the host does not have yet */
	u32 id;
};

static int tabfs_emit(struct tabfs_exp *x, u32 parent, struct dentry *dentry)
{
	struct inode *inode = d_inode(dentry);
	struct tabfs_inode *ti = TABFS_I(inode);
	struct timespec64 mtime = inode_get_mtime(inode);
	struct name_snapshot name;
	struct tabfs_rec *rec;
	u32 namelen, linklen = 0;
	size_t need;

	take_dentry_name_snapshot(&name, dentry);
	namelen = parent == ~0U ? 0 : name.name.len;
	if (S_ISLNK(inode->i_mode) && inode->i_link)
		linklen = strlen(inode->i_link);
	need = sizeof(*rec) + ALIGN(namelen + linklen, 4);
	if (x->len + need > TABFS_EXP_SIZE) {
		int err = need > TABFS_EXP_SIZE ? -ENAMETOOLONG :
			wasm_host_tabfs_export_part(x->id, WASM_PTR(x->buf), x->len, x->n);

		if (err < 0) {
			release_dentry_name_snapshot(&name);
			return err;
		}
		x->len = 0;
		x->n = 0;
	}
	rec = x->buf + x->len;
	memset(rec, 0, need);
	rec->parent = cpu_to_le32(parent);
	rec->ino = cpu_to_le32(inode->i_ino);
	rec->mode = cpu_to_le32(inode->i_mode);
	rec->uid = cpu_to_le32(i_uid_read(inode));
	rec->gid = cpu_to_le32(i_gid_read(inode));
	rec->mtime_lo = cpu_to_le32((u32)mtime.tv_sec);
	rec->mtime_hi = cpu_to_le32((u32)((u64)mtime.tv_sec >> 32));
	if (S_ISREG(inode->i_mode)) {
		u64 size = i_size_read(inode);

		/* what was written since sync_inodes_sb() */
		if (mapping_tagged(inode->i_mapping, PAGECACHE_TAG_DIRTY) ||
		    mapping_tagged(inode->i_mapping, PAGECACHE_TAG_WRITEBACK))
			filemap_write_and_wait(inode->i_mapping);
		rec->blob = cpu_to_le32(ti->blob);
		rec->blob_off_lo = cpu_to_le32((u32)ti->blob_off);
		rec->blob_off_hi = cpu_to_le32((u32)(ti->blob_off >> 32));
		rec->backed_lo = cpu_to_le32((u32)ti->backed);
		rec->backed_hi = cpu_to_le32((u32)(ti->backed >> 32));
		rec->size_lo = cpu_to_le32((u32)size);
		rec->size_hi = cpu_to_le32((u32)(size >> 32));
	}
	rec->namelen = cpu_to_le32(namelen | (ti->stored ? 1 << 16 : 0));
	rec->linklen = cpu_to_le32(linklen);
	memcpy(rec + 1, name.name.name, namelen);
	if (linklen)
		memcpy((void *)(rec + 1) + namelen, inode->i_link, linklen);
	release_dentry_name_snapshot(&name);
	x->len += need;
	x->n++;
	return 0;
}

/* the inodes of a mount that goes to the host, breadth first */
struct tabfs_node {
	struct dentry *dentry;
	u32 parent;
};

struct tabfs_tree {
	GENRADIX(struct tabfs_node) all;
	u32 n;
	u32 locked;		/* up to here, the directories are locked */
};

/* locks a directory, which gets its dentries, and adds what is in it */
static int tabfs_tree_add(struct tabfs_tree *t, u32 at)
{
	struct dentry *dir = genradix_ptr(&t->all, at)->dentry, *child;
	struct inode *inode = d_inode(dir);
	u32 n = 0, i;
	int err;

	inode_lock_shared(inode);
	t->locked = at + 1;
	err = tabfs_populate(inode, dir);
	if (err)
		return err;
	spin_lock(&dir->d_lock);
	hlist_for_each_entry(child, &dir->d_children, d_sib)
		if (simple_positive(child))
			n++;
	spin_unlock(&dir->d_lock);
	for (i = 0; i < n; i++)
		if (!genradix_ptr_alloc(&t->all, t->n + i, GFP_KERNEL))
			return -ENOMEM;
	spin_lock(&dir->d_lock);
	hlist_for_each_entry(child, &dir->d_children, d_sib) {
		if (n && simple_positive(child)) {
			struct tabfs_node *node = genradix_ptr(&t->all, t->n++);

			node->dentry = dget(child);
			node->parent = at;
			n--;
		}
	}
	spin_unlock(&dir->d_lock);
	return 0;
}

/*
 * The whole tree of a volume. Every directory gets its dentries. Most dirty
 * pages went to the store before (sync_inodes_sb), tabfs_emit() writes the
 * others.
 *
 * What the host gets must be the volume of one moment, because it is what a
 * program finds after a crash. So no name comes or goes meanwhile: a file on
 * its way from a directory that is still to come to one that is done would be
 * in none, and the host would forget it. And no file is written or cut, except
 * through a mapping. The locks are taken in the order of everybody else: the
 * directories from the top, then the data (tabfs_start_change()).
 *
 * The dentries stay until the host has the tree: the data of a file goes with
 * its last name.
 */
static int tabfs_export(struct super_block *sb)
{
	struct tabfs_sb *sbi = sb->s_fs_info;
	struct tabfs_exp x = { .id = sbi->index, .buf = sbi->exp };
	struct tabfs_tree t = {};
	struct tabfs_node *node;
	bool whole = false;
	int err = -ENOMEM;
	u32 i;

	genradix_init(&t.all);
	/* also: one sync at a time has the buffer, and hands over a tree or its failure */
	mutex_lock(&sb->s_vfs_rename_mutex);
	node = genradix_ptr_alloc(&t.all, 0, GFP_KERNEL);
	if (node) {
		node->dentry = dget(sb->s_root);
		node->parent = ~0U;
		t.n = 1;
		err = 0;
	}
	for (i = 0; i < t.n && !err; i++)
		if (d_is_dir(genradix_ptr(&t.all, i)->dentry))
			err = tabfs_tree_add(&t, i);
	down_write(&sbi->writes);
	for (i = 0; i < t.n && !err; i++) {
		node = genradix_ptr(&t.all, i);
		err = tabfs_emit(&x, node->parent, node->dentry);
	}
	if (!err) {
		whole = true;
		err = min(wasm_host_tabfs_export(x.id, WASM_PTR(x.buf), x.len, x.n), 0);
	}
	up_write(&sbi->writes);
	for (i = 0; i < t.locked; i++) {
		node = genradix_ptr(&t.all, i);
		if (d_is_dir(node->dentry))
			inode_unlock_shared(d_inode(node->dentry));
	}
	/* what was written is not saved, and the host has to say so: sync(2) does not */
	if (err && !whole)
		wasm_host_tabfs_export_fail(x.id, err);
	mutex_unlock(&sb->s_vfs_rename_mutex);
	for (i = 0; i < t.n; i++)
		dput(genradix_ptr(&t.all, i)->dentry);
	genradix_free(&t.all);
	return err;
}

static int tabfs_sync_fs(struct super_block *sb, int wait)
{
	struct tabfs_sb *sbi = sb->s_fs_info;

	/* the last sync of an unmount comes when the names are gone (tabfs_kill_sb) */
	if (wait && sbi->export && sb->s_root)
		return tabfs_export(sb);
	return 0;
}

static int tabfs_statfs(struct dentry *dentry, struct kstatfs *buf)
{
	struct tabfs_sb *sbi = dentry->d_sb->s_fs_info;
	u64 used = max_t(s64, atomic64_read(&sbi->bytes), 0);
	u64 size = sbi->size ? sbi->size : (u64)totalram_pages() << PAGE_SHIFT;

	used = min(used, size);
	buf->f_type = TABFS_MAGIC;
	buf->f_bsize = PAGE_SIZE;
	buf->f_namelen = NAME_MAX;
	buf->f_blocks = size >> PAGE_SHIFT;
	buf->f_bfree = buf->f_bavail = (size - used) >> PAGE_SHIFT;
	buf->f_files = 1 << 20;
	buf->f_ffree = (1 << 20) - min_t(u32, sbi->nent, 1 << 19);
	return 0;
}

static int tabfs_show_options(struct seq_file *m, struct dentry *root)
{
	struct tabfs_sb *sbi = root->d_sb->s_fs_info;

	seq_printf(m, ",index=%u", sbi->index);
	if (sbi->size)
		seq_printf(m, ",size=%lluk", sbi->size >> 10);
	if (sbi->export)
		seq_puts(m, ",export");
	return 0;
}

static const struct super_operations tabfs_sops = {
	.alloc_inode	= tabfs_alloc_inode,
	.free_inode	= tabfs_free_inode,
	.evict_inode	= tabfs_evict_inode,
	.drop_inode	= inode_just_drop,
	.statfs		= tabfs_statfs,
	.sync_fs	= tabfs_sync_fs,
	.show_options	= tabfs_show_options,
};

enum { Opt_index, Opt_size, Opt_export };

static const struct fs_parameter_spec tabfs_parameters[] = {
	fsparam_u32("index", Opt_index),
	fsparam_string("size", Opt_size),
	fsparam_flag("export", Opt_export),
	{}
};

static int tabfs_parse_param(struct fs_context *fc, struct fs_parameter *param)
{
	struct tabfs_sb *sbi = fc->s_fs_info;
	struct fs_parse_result result;
	int opt;

	opt = fs_parse(fc, tabfs_parameters, param, &result);
	if (opt == -ENOPARAM) {
		opt = vfs_parse_fs_param_source(fc, param);
		return opt == -ENOPARAM ? 0 : opt;
	}
	if (opt < 0)
		return opt;
	switch (opt) {
	case Opt_index:
		sbi->index = result.uint_32;
		break;
	case Opt_size:
		sbi->size = memparse(param->string, NULL);
		break;
	case Opt_export:
		sbi->export = true;
		break;
	}
	return 0;
}

static int tabfs_fill_super(struct super_block *sb, struct fs_context *fc)
{
	struct tabfs_sb *sbi = sb->s_fs_info;
	const struct tabfs_hdr *hdr;
	struct inode *inode;
	int size, err;
	u32 n;

	mutex_init(&sbi->lock);
	init_rwsem(&sbi->writes);
	xa_init(&sbi->links);
	sbi->layers = kcalloc(TABFS_LAYERS, sizeof(*sbi->layers), GFP_KERNEL);
	if (sbi->export)
		sbi->exp = kmalloc(TABFS_EXP_SIZE, GFP_KERNEL);
	if (!sbi->layers || (sbi->export && !sbi->exp))
		return -ENOMEM;
	for (n = 0; n < TABFS_LAYERS; n++) {
		struct tabfs_layer *l = &sbi->layers[n];

		size = wasm_host_tabfs_index(sbi->index, n, 0, 0);
		if (size < 0) {
			if (!n)
				return size;
			break;
		}
		if (size < sizeof(*hdr) + sizeof(struct tabfs_ent))
			return -EINVAL;
		l->size = size;
		l->data = alloc_pages_exact(size, GFP_KERNEL | __GFP_NOWARN);
		sbi->nlayers = n + 1;
		if (!l->data)
			return -ENOMEM;
		err = wasm_host_tabfs_index(sbi->index, n, WASM_PTR(l->data), size);
		if (err < 0)
			return err;
		hdr = l->data;
		l->nent = le32_to_cpu(hdr->nent);
		if (le32_to_cpu(hdr->magic) != TABFS_MAGIC || le32_to_cpu(hdr->version) != TABFS_VERSION ||
		    !l->nent || le32_to_cpu(hdr->total) != size ||
		    le32_to_cpu(hdr->names) > size ||
		    (u64)l->nent * sizeof(struct tabfs_ent) + sizeof(*hdr) > le32_to_cpu(hdr->names) ||
		    ((char *)l->data)[size - 1])
			return -EINVAL;
		l->ents = l->data + sizeof(*hdr);
		l->names = l->data + le32_to_cpu(hdr->names);
		l->blob = le32_to_cpu(hdr->blob);
		l->base = sbi->nent;
		sbi->nent += l->nent + 1;
		atomic64_add(le32_to_cpu(hdr->bytes_lo) | (u64)le32_to_cpu(hdr->bytes_hi) << 32, &sbi->bytes);
		if (!sbi->size)
			sbi->size = (u64)le32_to_cpu(hdr->size_kb) << 10;
	}

	/* the host gets the number of a page in 32 bits */
	sb->s_maxbytes = min_t(u64, MAX_LFS_FILESIZE, (u64)U32_MAX << PAGE_SHIFT);
	sb->s_blocksize = PAGE_SIZE;
	sb->s_blocksize_bits = PAGE_SHIFT;
	sb->s_magic = TABFS_MAGIC;
	sb->s_op = &tabfs_sops;
	sb->s_xattr = sbi->export ? NULL : tabfs_xattrs;
	/* a write asks only once whether the file has set-ID bits or capabilities */
	sb->s_flags |= SB_NOSEC;
	sb->s_d_flags = DCACHE_DONTCACHE;
	sb->s_time_gran = 1;
	err = super_setup_bdi(sb);
	if (err)
		return err;
	sb->s_bdi->ra_pages = TABFS_SEGS;
	sb->s_bdi->io_pages = TABFS_SEGS;

	for (n = 0; n < sbi->nlayers; n++)
		if (!S_ISDIR(le16_to_cpu(sbi->layers[n].ents[0].mode)))
			return -EINVAL;
	inode = tabfs_iget(sb, 0, 0);
	for (n = 1; inode && n < sbi->nlayers; n++)
		tabfs_add_range(TABFS_I(inode), n, &sbi->layers[n].ents[0]);
	sb->s_root = d_make_root(inode);
	return sb->s_root ? 0 : -ENOMEM;
}

static int tabfs_get_tree(struct fs_context *fc)
{
	return get_tree_nodev(fc, tabfs_fill_super);
}

static void tabfs_free_fc(struct fs_context *fc)
{
	kfree(fc->s_fs_info);
}

static const struct fs_context_operations tabfs_context_ops = {
	.free		= tabfs_free_fc,
	.parse_param	= tabfs_parse_param,
	.get_tree	= tabfs_get_tree,
};

static int tabfs_init_fs_context(struct fs_context *fc)
{
	struct tabfs_sb *sbi = kzalloc(sizeof(*sbi), GFP_KERNEL);

	if (!sbi)
		return -ENOMEM;
	fc->s_fs_info = sbi;
	fc->ops = &tabfs_context_ops;
	return 0;
}

static void tabfs_kill_sb(struct super_block *sb)
{
	struct tabfs_sb *sbi = sb->s_fs_info;

	if (sbi && sb->s_root) {
		struct inode *inode;
		unsigned long link;

		if (sbi->export)
			sync_filesystem(sb);
		/* the inodes that their names of the image kept */
		xa_for_each(&sbi->links, link, inode) {
			xa_erase(&sbi->links, link);
			TABFS_I(inode)->link = 0;
			iput(inode);
		}
	}
	kill_anon_super(sb);
	if (sbi) {
		u32 n;

		for (n = 0; sbi->layers && n < sbi->nlayers; n++)
			if (sbi->layers[n].data)
				free_pages_exact(sbi->layers[n].data, sbi->layers[n].size);
		simple_xattr_cache_cleanup(&sbi->xattrs);
		kfree(sbi->layers);
		kfree(sbi->exp);
		kfree(sbi);
	}
}

static struct file_system_type tabfs_fs_type = {
	.name		= "tabfs",
	.init_fs_context = tabfs_init_fs_context,
	.parameters	= tabfs_parameters,
	.kill_sb	= tabfs_kill_sb,
	.fs_flags	= FS_ALLOW_IDMAP,
};

static void tabfs_init_once(void *p)
{
	struct tabfs_inode *ti = p;

	inode_init_once(&ti->vfs_inode);
}

static int __init tabfs_init(void)
{
	tabfs_inode_cachep = kmem_cache_create("tabfs_inode", sizeof(struct tabfs_inode), 0,
					       SLAB_RECLAIM_ACCOUNT | SLAB_ACCOUNT, tabfs_init_once);
	if (!tabfs_inode_cachep)
		return -ENOMEM;
	tabfs_irq = !request_irq(WASM_IRQ_TABFS, tabfs_interrupt, 0, "tabfs", NULL);
	return register_filesystem(&tabfs_fs_type);
}
fs_initcall(tabfs_init);
