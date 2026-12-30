// SPDX-License-Identifier: GPL-2.0-only
/*
 * AES-GCM of a WebAssembly kernel: the host has Web Crypto, which uses the AES
 * instructions of the computer on a thread of its own.
 *
 * Its answer comes later: the host raises the interrupt, and gcm_done() tells
 * which requests are done. It takes whole messages only, and some microseconds
 * for each, so a short one is for the code of the kernel.
 */

#include <linux/types.h>
#include <crypto/aes.h>
#include <crypto/gcm.h>
#include <crypto/internal/aead.h>
#include <crypto/scatterwalk.h>
#include <linux/interrupt.h>
#include <linux/module.h>
#include <linux/scatterlist.h>
#include <linux/workqueue.h>
#include <asm/host.h>
#include <asm/hostdev.h>

/* a piece of memory; the layout is that of the host */
struct wasm_gcm_seg {
	__le64 addr;
	__le32 len;
	__le32 pad;
};

/*
 * gcm_open: 0 or a negative errno (no Web Crypto). gcm_key: a number for the
 * key, or a negative errno. gcm_free: nothing uses that number any more.
 * gcm_crypt: starts a request: 1 encrypts; the pieces are the ones of the source
 * and then the ones of the destination, both behind the @assoclen bytes at @aad.
 * The host has read the source when the call returns; a negative errno: it did
 * not take the request. gcm_done: the next request that is done, 0 if there is
 * none, and its errno: the destination is written.
 */
WASM_HOSTDEV(gcm_open) int wasm_host_gcm_open(void);
WASM_HOSTDEV(gcm_key) int wasm_host_gcm_key(const u8 *key, unsigned int len);
WASM_HOSTDEV(gcm_free) void wasm_host_gcm_free(int key);
WASM_HOSTDEV(gcm_crypt) int wasm_host_gcm_crypt(void *req, int key, int enc,
		const struct wasm_gcm_seg *segs, unsigned int nsrc,
		unsigned int ndst, const u8 *iv, const u8 *aad,
		unsigned int assoclen, unsigned int authsize);
WASM_HOSTDEV(gcm_done) unsigned long wasm_host_gcm_done(int *err);

#define WASM_GCM_SEGS	20	/* of the source, and of the destination */
#define WASM_GCM_AAD	32

/* on an M4 in Chrome: 4 KiB are 30 % faster by the host, 1 KiB is not */
static unsigned int wasm_gcm_min = 2048;
module_param_named(min, wasm_gcm_min, uint, 0644);
MODULE_PARM_DESC(min, "shorter messages are for the code of the kernel");

struct wasm_gcm {
	struct crypto_aead *sw;
	int key;
};

static int wasm_gcm_setkey(struct crypto_aead *tfm, const u8 *key,
			   unsigned int len)
{
	struct wasm_gcm *ctx = crypto_aead_ctx(tfm);
	int err;

	crypto_aead_clear_flags(ctx->sw, CRYPTO_TFM_REQ_MASK);
	crypto_aead_set_flags(ctx->sw, crypto_aead_get_flags(tfm) &
			      CRYPTO_TFM_REQ_MASK);
	err = crypto_aead_setkey(ctx->sw, key, len);
	if (err)
		return err;
	if (ctx->key > 0)
		wasm_host_gcm_free(ctx->key);
	/* Chrome has no AES-192: then all is for the code of the kernel */
	ctx->key = len == AES_KEYSIZE_192 ? 0 : wasm_host_gcm_key(key, len);
	return 0;
}

static int wasm_gcm_setauthsize(struct crypto_aead *tfm, unsigned int size)
{
	struct wasm_gcm *ctx = crypto_aead_ctx(tfm);

	return crypto_gcm_check_authsize(size) ?:
	       crypto_aead_setauthsize(ctx->sw, size);
}

/* the pieces of @len bytes behind the first @skip ones, 0: too many */
static unsigned int wasm_gcm_segs(struct wasm_gcm_seg *segs,
				  struct scatterlist *sg, unsigned int skip,
				  unsigned int len)
{
	unsigned int n = 0;

	for (; len && sg; sg = sg_next(sg)) {
		unsigned int part = sg->length;

		if (skip >= part) {
			skip -= part;
			continue;
		}
		if (n == WASM_GCM_SEGS)
			return 0;
		part = min(part - skip, len);
		segs[n].addr = cpu_to_le64((unsigned long)sg_virt(sg) + skip);
		segs[n].len = cpu_to_le32(part);
		segs[n++].pad = 0;
		skip = 0;
		len -= part;
	}
	return len ? 0 : n;
}

static int wasm_gcm_sw(struct aead_request *req, int enc)
{
	struct wasm_gcm *ctx = crypto_aead_ctx(crypto_aead_reqtfm(req));
	struct aead_request *sub = aead_request_ctx(req);

	aead_request_set_tfm(sub, ctx->sw);
	aead_request_set_callback(sub, req->base.flags, req->base.complete,
				  req->base.data);
	aead_request_set_crypt(sub, req->src, req->dst, req->cryptlen, req->iv);
	aead_request_set_ad(sub, req->assoclen);
	return enc ? crypto_aead_encrypt(sub) : crypto_aead_decrypt(sub);
}

static int wasm_gcm_crypt(struct aead_request *req, int enc)
{
	struct crypto_aead *tfm = crypto_aead_reqtfm(req);
	struct wasm_gcm *ctx = crypto_aead_ctx(tfm);
	unsigned int tag = crypto_aead_authsize(tfm), nsrc, ndst;
	struct wasm_gcm_seg segs[2 * WASM_GCM_SEGS];
	u8 aad[WASM_GCM_AAD];

	if (ctx->key <= 0 || req->cryptlen < wasm_gcm_min ||
	    req->assoclen > sizeof(aad))
		return wasm_gcm_sw(req, enc);
	nsrc = wasm_gcm_segs(segs, req->src, req->assoclen, req->cryptlen);
	if (!nsrc)
		return wasm_gcm_sw(req, enc);
	ndst = wasm_gcm_segs(segs + nsrc, req->dst, req->assoclen,
			     enc ? req->cryptlen + tag : req->cryptlen - tag);
	if (!ndst)
		return wasm_gcm_sw(req, enc);
	memcpy_from_sglist(aad, req->src, 0, req->assoclen);
	WRITE_ONCE(wasm_host_asker, current);
	atomic_inc(&wasm_host_owes);
	if (!wasm_host_gcm_crypt(req, ctx->key, enc, segs, nsrc, ndst, req->iv,
				 aad, req->assoclen, tag))
		return -EINPROGRESS;
	atomic_dec(&wasm_host_owes);
	return wasm_gcm_sw(req, enc);
}

static int wasm_gcm_encrypt(struct aead_request *req)
{
	return wasm_gcm_crypt(req, 1);
}

static int wasm_gcm_decrypt(struct aead_request *req)
{
	return wasm_gcm_crypt(req, 0);
}

static void wasm_gcm_work(struct work_struct *work)
{
	struct aead_request *req;
	int err;

	while ((req = (void *)wasm_host_gcm_done(&err))) {
		atomic_dec(&wasm_host_owes);
		aead_request_complete(req, err);
	}
}

static DECLARE_WORK(wasm_gcm_bh, wasm_gcm_work);

static irqreturn_t wasm_gcm_interrupt(int irq, void *data)
{
	queue_work(system_bh_highpri_wq, &wasm_gcm_bh);
	return IRQ_HANDLED;
}

static int wasm_gcm_init(struct crypto_aead *tfm)
{
	struct wasm_gcm *ctx = crypto_aead_ctx(tfm);

	ctx->sw = crypto_alloc_aead("gcm(aes)", 0,
				    CRYPTO_ALG_ASYNC | CRYPTO_ALG_NEED_FALLBACK);
	if (IS_ERR(ctx->sw))
		return PTR_ERR(ctx->sw);
	crypto_aead_set_reqsize(tfm, sizeof(struct aead_request) +
				crypto_aead_reqsize(ctx->sw));
	return 0;
}

static void wasm_gcm_exit(struct crypto_aead *tfm)
{
	struct wasm_gcm *ctx = crypto_aead_ctx(tfm);

	if (ctx->key > 0)
		wasm_host_gcm_free(ctx->key);
	crypto_free_aead(ctx->sw);
}

static struct aead_alg wasm_gcm_alg = {
	.init		= wasm_gcm_init,
	.exit		= wasm_gcm_exit,
	.setkey		= wasm_gcm_setkey,
	.setauthsize	= wasm_gcm_setauthsize,
	.encrypt	= wasm_gcm_encrypt,
	.decrypt	= wasm_gcm_decrypt,
	.ivsize		= GCM_AES_IV_SIZE,
	.maxauthsize	= AES_BLOCK_SIZE,
	.chunksize	= AES_BLOCK_SIZE,
	.base = {
		.cra_name		= "gcm(aes)",
		.cra_driver_name	= "gcm-aes-webcrypto",
		.cra_priority		= 400,
		.cra_flags		= CRYPTO_ALG_ASYNC |
					  CRYPTO_ALG_NEED_FALLBACK,
		.cra_blocksize		= 1,
		.cra_ctxsize		= sizeof(struct wasm_gcm),
		.cra_module		= THIS_MODULE,
	},
};

static int __init wasm_gcm_register(void)
{
	int err;

	if (wasm_host_gcm_open() < 0)
		return -ENODEV;
	err = request_irq(WASM_IRQ_GCM, wasm_gcm_interrupt, 0, "gcm", NULL);
	if (err)
		return err;
	err = crypto_register_aead(&wasm_gcm_alg);
	if (err)
		free_irq(WASM_IRQ_GCM, NULL);
	return err;
}
module_init(wasm_gcm_register);

MODULE_DESCRIPTION("AES-GCM by the Web Crypto API of the host");
MODULE_LICENSE("GPL");
