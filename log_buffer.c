#include "log_buffer.h"

static LIST_HEAD(lb_list);
static DEFINE_MUTEX(lb_list_lock);

__printf(2, 3)
int log_buffer_write(struct log_buffer *lb, const char *fmt, ...)
{
	char tmp[LB_MAX_MSG];
	unsigned long flags;
	size_t len, first;
	va_list args;

	if (IS_ERR_OR_NULL(lb) || !fmt)
		return -EINVAL;

	/* 1. Expand the format; leave one byte spare for the EOL */
	va_start(args, fmt);
	len = vscnprintf(tmp, sizeof(tmp) - 1, fmt, args);
	va_end(args);

	if (!len)
		return 0;
	if (tmp[len - 1] != '\n')
		tmp[len++] = '\n';

	/* 2. Copy into the ring under the lock */
	spin_lock_irqsave(&lb->lock, flags);

	first = min(len, lb->size - lb->head);	/* bytes until the end */
	memcpy((char *)lb->base + lb->head, tmp, first);
	if (first < len)			/* wrap: remainder goes to the start */
		memcpy(lb->base, tmp + first, len - first);

	if (lb->head + len >= lb->size)
		lb->wrapped = true;
	lb->head = (lb->head + len) % lb->size;

	spin_unlock_irqrestore(&lb->lock, flags);

	return len;
}
EXPORT_SYMBOL_GPL(log_buffer_write);

static struct log_buffer * lb_create (struct device_node *np)
{
    struct log_buffer *lb;
    struct reserved_mem *rmem;
    int ret;

    /* 3.1. Allocate struct log_buffer */
    lb = kzalloc(sizeof(struct log_buffer), GFP_KERNEL);
    if (!lb)
        return ERR_PTR(-ENOMEM);

    /* 3.2. Populate basic info in struct log_buffer */
    lb->np = of_node_get(np);          // for refcount
	lb->name = np->name;

    /* 3.3. Memory related stuff */
    rmem = of_reserved_mem_lookup(np);
	if (!rmem) {
		ret = -EINVAL;
		goto err_free;
	}
	lb->phys = rmem->base;
	lb->size = rmem->size;
	lb->base = memremap(lb->phys, lb->size, MEMREMAP_WC);
	if (!lb->base) {
		ret = -ENOMEM;
		goto err_free;
	}
	memset(lb->base, 0, lb->size);

    /* 3.4. synchronization and kref handling */
    spin_lock_init(&lb->lock);
	kref_init(&lb->ref);
	INIT_LIST_HEAD(&lb->node);

	return lb;

err_free:
	of_node_put(np);
	kfree(lb);
	return ERR_PTR(ret);               /* declare `int ret` */

}

struct log_buffer * log_buffer_get(struct device *dev)
{
    struct log_buffer * lb;
    struct device_node *np;
    int idx;

    /* 1. Check if the request is valid */
    // 1.1 Check if "dev" has "log_buffer" memory-region-name
    idx = of_property_match_string(dev->of_node, "memory-region-names", "log-buffer");
    if (idx < 0)
		return ERR_PTR(-ENOENT);

    // 1.2 get the corresponding phandle in memory-region
    np = of_parse_phandle(dev->of_node, "memory-region", idx);
    if (!np)
		return ERR_PTR(-ENOENT);

    // 1.3 Check if the phadle is actually intended as log_buffer
    if (!of_device_is_compatible(np, "log-buffer-region")) {
		lb = ERR_PTR(-EINVAL);
		goto out_put;
	}

    /* 2. Check if the list already contains an entry for this. */
    mutex_lock(&lb_list_lock);
    list_for_each_entry(lb, &lb_list, node) {
		if (lb->np == np) {
			kref_get(&lb->ref);
			goto out_unlock;
		}
	}

    /* 3. Else, create new one */
    lb = lb_create (np);
    	if (!IS_ERR(lb))
		list_add_tail(&lb->node, &lb_list);

out_unlock:
	mutex_unlock(&lb_list_lock);
out_put:
	of_node_put(np);
	return lb;
}
EXPORT_SYMBOL_GPL(log_buffer_get);

static void log_buffer_remove(struct kref *kref)
{

    struct log_buffer *lb = container_of(kref, struct log_buffer, ref);

    /* 3. If yes, Remove the given lb from global list */
    list_del(&lb->node);


    /* 7. Release mutex lb_list_lock */
    /* Releasing is safe here (instead at the end)
     * because nothin can find lb as its removed from list
     * and also optimized as doing everything inside lock is unnecessary. */
    mutex_unlock(&lb_list_lock);

    /* 4. Drop lb->node */
    of_node_put(lb->np);

    /* unmap the rmem */
    memunmap(lb->base);

    /* 6. kfree lb */
    kfree(lb);
}

void log_buffer_put(struct log_buffer *lb)
{
    /* 1.  Acquire mutex lb_list_lock */
    /* 2. Drop the lb->ref and check if it is zero. */
    kref_put_mutex(&lb->ref, log_buffer_remove, &lb_list_lock);
}
EXPORT_SYMBOL_GPL(log_buffer_put);

static int __init log_buffer_init(void)
{
    pr_info("Log buffer driver is loaded\n");

    return 0;
}

static void __exit log_buffer_exit(void)
{
    pr_info("Log buffer driver exited\n");
}

module_init(log_buffer_init);
module_exit(log_buffer_exit);
MODULE_LICENSE("GPL");