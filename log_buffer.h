#include <linux/module.h>
#include <linux/init.h>
#include <linux/of.h>
#include <linux/mod_devicetable.h>
#include <linux/sysfs.h>
#include <linux/of_reserved_mem.h>
#include <linux/io.h>
#include <linux/slab.h>
#include <linux/mutex.h>
#include <linux/spinlock.h>
#include <linux/kref.h>
#include <linux/list.h>

#define LB_MAX_MSG	256	/* incl. trailing '\n' */

struct log_buffer {
	struct list_head node;		/* entry on the global list */
	struct device_node *np;		/* reserved-memory node, used for matching */
	const char *name;

	phys_addr_t phys;		/* from of_reserved_mem_lookup() */
	void *base;			/* memremap()ed region */
	size_t size;			/* region size */

	size_t head;			/* next write offset, 0..size-1 */
	bool wrapped;

	spinlock_t lock;	/* to protect writes to buffer */
	struct kref ref;
};

struct log_buffer *log_buffer_get(struct device *dev);
void log_buffer_put(struct log_buffer *lb);

__printf(2, 3)
int log_buffer_write (struct log_buffer *lb, const char *fmt, ...);
