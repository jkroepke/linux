// SPDX-License-Identifier: GPL-2.0-only
/* The console of the host as /dev/hvc0 */

#include <linux/console.h>
#include <linux/init.h>
#include <linux/irq.h>
#include <asm/host.h>
#include <asm/irq.h>

#include "../../../drivers/tty/hvc/hvc_console.h"

static ssize_t wasm_hvc_get(uint32_t vtermno, u8 *buf, size_t count)
{
	return wasm_host_read((char *)buf, count);
}

static ssize_t wasm_hvc_put(uint32_t vtermno, const u8 *buf, size_t count)
{
	wasm_host_write(1, (const char *)buf, count);
	return count;
}

static const struct hv_ops wasm_hvc_ops = {
	.get_chars = wasm_hvc_get,
	.put_chars = wasm_hvc_put,
	.notifier_add = notifier_add_irq,
	.notifier_del = notifier_del_irq,
	.notifier_hangup = notifier_hangup_irq,
};

static int __init wasm_hvc_console_init(void)
{
	hvc_instantiate(0, 0, &wasm_hvc_ops);
	return 0;
}
console_initcall(wasm_hvc_console_init);

static int __init wasm_hvc_init(void)
{
	return PTR_ERR_OR_ZERO(hvc_alloc(0, WASM_IRQ_CONSOLE, &wasm_hvc_ops, 4096));
}
device_initcall(wasm_hvc_init);
