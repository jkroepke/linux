// SPDX-License-Identifier: GPL-2.0-only
/*
 * A second terminal of the host of a WebAssembly kernel, /dev/hvc1: the
 * line between the host and the init of a pod (start and stop of the
 * containers), so that the console stays the log of the pod.
 */

#include <linux/init.h>
#include <linux/irq.h>
#include <asm/hostdev.h>

#include "hvc_console.h"

/* without waiting: the number of bytes, 0 if there are none */
WASM_HOSTDEV(pod_read) int wasm_host_pod_read(u8 *buf, unsigned int len);
WASM_HOSTDEV(pod_write) int wasm_host_pod_write(const u8 *buf,
						unsigned int len);

static ssize_t hvc_wasm_pod_get(uint32_t vtermno, u8 *buf, size_t count)
{
	int n = wasm_host_pod_read(buf, count);

	return n < 0 ? 0 : n;
}

static ssize_t hvc_wasm_pod_put(uint32_t vtermno, const u8 *buf, size_t count)
{
	wasm_host_pod_write(buf, count);
	return count;
}

static const struct hv_ops hvc_wasm_pod_ops = {
	.get_chars = hvc_wasm_pod_get,
	.put_chars = hvc_wasm_pod_put,
	.notifier_add = notifier_add_irq,
	.notifier_del = notifier_del_irq,
	.notifier_hangup = notifier_hangup_irq,
};

static int __init hvc_wasm_pod_init(void)
{
	return PTR_ERR_OR_ZERO(hvc_alloc(1, WASM_IRQ_POD, &hvc_wasm_pod_ops,
					 4096));
}
device_initcall(hvc_wasm_pod_init);
