// SPDX-License-Identifier: GPL-2.0-only
/*
 * 9P to the host of a WebAssembly kernel.
 *
 * No queue and no copy: a request is one call of the host with the
 * addresses of the request, of the buffer for the answer and of the pages
 * for the data. The memory of the kernel is the linear memory of the
 * module, so the host reads and writes it in place. A host that has the
 * answer at hand (a file in memory, a synchronous read of a local file)
 * writes it before the call returns, and the caller never sleeps. Else the
 * call returns 0, and the host raises the interrupt when the answer is
 * written; p9_done() then names the tag.
 *
 * mount -t 9p -o trans=wasm <tag> <dir>
 */

#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/fs_context.h>
#include <linux/highmem.h>
#include <linux/interrupt.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/uio.h>
#include <linux/unaligned.h>
#include <net/9p/9p.h>
#include <net/9p/client.h>
#include <net/9p/transport.h>
#include <asm/hostdev.h>

/* a piece of the data of a read or write; the layout is that of the host */
struct p9_wasm_seg {
	__le64 addr;
	__le32 len;
	__le32 pad;
};

/*
 * p9_open: the channel of the file system with this tag, or a negative
 * errno. p9_request: > 0 the answer is written, 0 it follows, < 0 errno.
 * @nin segments take the data of a read after the first @rc_hdr bytes of the
 * answer, @nout segments follow them and have the data of a write.
 * p9_done: the tag of an answer that followed, or -1. p9_cancel: the host
 * must not write the answer of this tag anymore.
 */
WASM_HOSTDEV(p9_open) int wasm_host_p9_open(const char *tag, unsigned int len);
WASM_HOSTDEV(p9_close) void wasm_host_p9_close(int chan);
WASM_HOSTDEV(p9_request) int wasm_host_p9_request(int chan, unsigned int tag,
		const void *tc, unsigned int tc_len,
		void *rc, unsigned int rc_len, unsigned int rc_hdr,
		const struct p9_wasm_seg *segs, unsigned int nin,
		unsigned int nout);
WASM_HOSTDEV(p9_done) int wasm_host_p9_done(int chan);
WASM_HOSTDEV(p9_cancel) void wasm_host_p9_cancel(int chan, unsigned int tag);

#define P9_WASM_CHANS	8
/* without a queue the only limit is the buffer of a request */
#define P9_WASM_MAXSIZE	(1024 * 1024)
#define P9_WASM_PAGES	(P9_WASM_MAXSIZE / PAGE_SIZE + 2)

static struct p9_client *p9_wasm_clients[P9_WASM_CHANS];

static int p9_wasm_chan(struct p9_client *client)
{
	return (long)client->trans;
}

static void p9_wasm_answered(struct p9_client *client, struct p9_req_t *req)
{
	req->rc.size = get_unaligned_le32(req->rc.sdata);
	p9_client_cb(client, req, REQ_STATUS_RCVD);
}

static irqreturn_t p9_wasm_interrupt(int irq, void *dev)
{
	int chan, tag;

	for (chan = 0; chan < P9_WASM_CHANS; chan++) {
		struct p9_client *client = p9_wasm_clients[chan];

		if (!client)
			continue;
		while ((tag = wasm_host_p9_done(chan)) >= 0) {
			struct p9_req_t *req = p9_tag_lookup(client, tag);

			if (!req)
				continue;
			if (READ_ONCE(req->status) == REQ_STATUS_SENT)
				p9_wasm_answered(client, req);
			p9_req_put(client, req);
		}
	}
	return IRQ_HANDLED;
}

static int p9_wasm_call(struct p9_client *client, struct p9_req_t *req,
			unsigned int rc_len, unsigned int rc_hdr,
			const struct p9_wasm_seg *segs, unsigned int nin,
			unsigned int nout)
{
	int r;

	WRITE_ONCE(req->status, REQ_STATUS_SENT);
	r = wasm_host_p9_request(p9_wasm_chan(client), req->tc.tag,
				 req->tc.sdata, req->tc.size,
				 req->rc.sdata, rc_len, rc_hdr,
				 segs, nin, nout);
	if (r > 0)
		p9_wasm_answered(client, req);
	return r < 0 ? -EIO : 0;
}

static int p9_wasm_request(struct p9_client *client, struct p9_req_t *req)
{
	return p9_wasm_call(client, req, req->rc.capacity, req->rc.capacity,
			    NULL, 0, 0);
}

/*
 * The pages behind @iter as segments; pages that follow each other in the
 * memory are one segment (a large folio). Returns the number of bytes.
 */
static ssize_t p9_wasm_map(struct iov_iter *iter, size_t len,
			   struct page ***pages, unsigned int *npages,
			   struct p9_wasm_seg *segs, unsigned int *nsegs)
{
	size_t offs, left;
	ssize_t n;
	unsigned int i, s = 0;
	char *end = NULL;

	n = iov_iter_extract_pages(iter, pages, len, P9_WASM_PAGES, 0, &offs);
	if (n <= 0)
		return n ? n : -EFAULT;
	*npages = DIV_ROUND_UP(offs + n, PAGE_SIZE);
	left = n;
	for (i = 0; left; i++) {
		char *addr = (char *)page_address((*pages)[i]) + offs;
		size_t part = min_t(size_t, left, PAGE_SIZE - offs);

		if (s && addr == end) {
			le32_add_cpu(&segs[s - 1].len, part);
		} else {
			segs[s].addr = cpu_to_le64((unsigned long)addr);
			segs[s].len = cpu_to_le32(part);
			segs[s].pad = 0;
			s++;
		}
		end = addr + part;
		left -= part;
		offs = 0;
	}
	*nsegs = s;
	return n;
}

static int p9_wasm_zc_request(struct p9_client *client, struct p9_req_t *req,
			      struct iov_iter *uidata, struct iov_iter *uodata,
			      int inlen, int outlen, int in_hdr_len)
{
	struct iov_iter *iter = uodata ? uodata : uidata;
	int len = uodata ? outlen : inlen;
	struct page **pages = NULL;
	struct p9_wasm_seg *segs;
	unsigned int npages = 0, nsegs = 0;
	bool pinned = iov_iter_extract_will_pin(iter);
	ssize_t n;
	int err;

	segs = kmalloc_array(len / PAGE_SIZE + 2, sizeof(*segs), GFP_NOFS);
	if (!segs) {
		p9_req_put(client, req);
		return -ENOMEM;
	}
	n = p9_wasm_map(iter, len, &pages, &npages, segs, &nsegs);
	if (n < 0) {
		kfree(segs);
		p9_req_put(client, req);
		return n;
	}
	if (n != len) {
		/* the count is the last field of Tread and Twrite */
		put_unaligned_le32(n, &req->tc.sdata[req->tc.size - 4]);
		len = n;
	}
	if (uodata)
		put_unaligned_le32(req->tc.size + len, &req->tc.sdata[0]);

	err = p9_wasm_call(client, req, in_hdr_len, in_hdr_len, segs,
			   uodata ? 0 : nsegs, uodata ? nsegs : 0);
	if (err) {
		p9_req_put(client, req);
	} else {
		err = io_wait_event_killable(req->wq,
				READ_ONCE(req->status) >= REQ_STATUS_RCVD);
		/* the pages go away now */
		if (err)
			wasm_host_p9_cancel(p9_wasm_chan(client), req->tc.tag);
	}

	if (pinned)
		unpin_user_pages(pages, npages);
	kvfree(pages);
	kfree(segs);
	return err;
}

/* the answer may still come: the client sends a flush */
static int p9_wasm_cancel(struct p9_client *client, struct p9_req_t *req)
{
	return 1;
}

static int p9_wasm_cancelled(struct p9_client *client, struct p9_req_t *req)
{
	wasm_host_p9_cancel(p9_wasm_chan(client), req->tc.tag);
	p9_req_put(client, req);
	return 0;
}

static int p9_wasm_create(struct p9_client *client, struct fs_context *fc)
{
	const char *tag = fc->source;
	int chan;

	if (!tag)
		return -EINVAL;
	chan = wasm_host_p9_open(tag, strlen(tag));
	if (chan < 0 || chan >= P9_WASM_CHANS || p9_wasm_clients[chan]) {
		pr_err("no file system %s\n", tag);
		return chan < 0 ? chan : -EBUSY;
	}
	p9_wasm_clients[chan] = client;
	client->trans = (void *)(long)chan;
	client->status = Connected;
	return 0;
}

static void p9_wasm_close(struct p9_client *client)
{
	int chan = p9_wasm_chan(client);

	client->status = Disconnected;
	p9_wasm_clients[chan] = NULL;
	wasm_host_p9_close(chan);
}

static struct p9_trans_module p9_wasm_trans = {
	.name = "wasm",
	.create = p9_wasm_create,
	.close = p9_wasm_close,
	.request = p9_wasm_request,
	.zc_request = p9_wasm_zc_request,
	.cancel = p9_wasm_cancel,
	.cancelled = p9_wasm_cancelled,
	.maxsize = P9_WASM_MAXSIZE,
	.pooled_rbuffers = false,
	.supports_vmalloc = true,
	.def = true,
	.owner = THIS_MODULE,
};

static int __init p9_wasm_init(void)
{
	int err;

	err = request_irq(WASM_IRQ_9P, p9_wasm_interrupt, 0, "9p", NULL);
	if (err)
		return err;
	v9fs_register_trans(&p9_wasm_trans);
	return 0;
}

static void __exit p9_wasm_exit(void)
{
	v9fs_unregister_trans(&p9_wasm_trans);
	free_irq(WASM_IRQ_9P, NULL);
}

module_init(p9_wasm_init);
module_exit(p9_wasm_exit);

MODULE_ALIAS_9P("wasm");
MODULE_DESCRIPTION("9P transport to the host of a WebAssembly kernel");
MODULE_LICENSE("GPL");
