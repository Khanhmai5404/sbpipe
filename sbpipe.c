// SPDX-License-Identifier: GPL-2.0
/*
 * sbpipe - character device hoat dong nhu pipe (phat trien tu simplebuf)
 *   /dev/sbpipe0, /dev/sbpipe1: ring buffer rieng, mutex rieng, wait queue rieng.
 *
 * Build voi -DSBPIPE_BUG_NOLOCK de tao ban driver CO Y BO LOCK (dung cho test
 * "bo test phai phat hien duoc loi that").
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/wait.h>
#include <linux/poll.h>
#include <linux/sched/signal.h>
#include <linux/version.h>

#define SBPIPE_NDEV   2
#define SBPIPE_ATOMIC 64   /* write <= 64 byte phai duoc luu tron ven */

static unsigned int capacity = 4096;
module_param(capacity, uint, 0444);
MODULE_PARM_DESC(capacity, "Dung luong ring buffer moi thiet bi (byte, >= 64)");

struct sbpipe_dev {
	struct mutex lock;          /* bao ve buf, head, count, writers */
	wait_queue_head_t rq;       /* reader cho du lieu */
	wait_queue_head_t wq;       /* writer cho cho trong */
	u8 *buf;
	size_t cap;
	size_t head;                /* vi tri byte cu nhat */
	size_t count;               /* 0 <= count <= cap */
	int writers;                /* so file dang mo de ghi */
	struct cdev cdev;
};

static struct sbpipe_dev *devs[SBPIPE_NDEV];
static dev_t sb_devt;
static struct class *sb_class;

/* Ban loi co y: bo lock o duong du lieu (read/write). */
#ifdef SBPIPE_BUG_NOLOCK
#define sb_lock(d)   0
#define sb_unlock(d) do { } while (0)
#else
#define sb_lock(d)   mutex_lock_interruptible(&(d)->lock)
#define sb_unlock(d) mutex_unlock(&(d)->lock)
#endif

static int sbpipe_open(struct inode *inode, struct file *f)
{
	struct sbpipe_dev *d = container_of(inode->i_cdev, struct sbpipe_dev, cdev);

	f->private_data = d;
	stream_open(inode, f);              /* lseek() -> -ESPIPE */

	if (f->f_mode & FMODE_WRITE) {
		mutex_lock(&d->lock);
		d->writers++;
		mutex_unlock(&d->lock);
	}
	return 0;
}

static int sbpipe_release(struct inode *inode, struct file *f)
{
	struct sbpipe_dev *d = f->private_data;

	if (f->f_mode & FMODE_WRITE) {
		mutex_lock(&d->lock);
		d->writers--;
		mutex_unlock(&d->lock);
		wake_up_interruptible(&d->rq);  /* reader thay writers == 0 -> EOF */
	}
	return 0;
}

static ssize_t sbpipe_read(struct file *f, char __user *ubuf, size_t len, loff_t *ppos)
{
	struct sbpipe_dev *d = f->private_data;
	size_t n, first;

	if (!len)
		return 0;

	if (sb_lock(d))
		return -ERESTARTSYS;

	while (d->count == 0) {
		if (READ_ONCE(d->writers) == 0) {
			sb_unlock(d);
			return 0;                   /* EOF */
		}
		sb_unlock(d);                       /* nha lock TRUOC khi ngu */
		if (f->f_flags & O_NONBLOCK)
			return -EAGAIN;
		if (wait_event_interruptible(d->rq,
				READ_ONCE(d->count) > 0 || READ_ONCE(d->writers) == 0))
			return -ERESTARTSYS;
		if (sb_lock(d))                     /* lay lock lai, kiem tra lai dieu kien */
			return -ERESTARTSYS;
	}

	n = min(len, d->count);
	first = min(n, d->cap - d->head);

	/* Chi cap nhat head/count sau khi copy thanh cong -> -EFAULT khong doi buffer */
	if (copy_to_user(ubuf, d->buf + d->head, first) ||
	    (n > first && copy_to_user(ubuf + first, d->buf, n - first))) {
		sb_unlock(d);
		return -EFAULT;
	}
	d->head = (d->head + n) % d->cap;
	d->count -= n;
	sb_unlock(d);

	wake_up_interruptible(&d->wq);              /* da co cho trong */
	return n;
}

static ssize_t sbpipe_write(struct file *f, const char __user *ubuf, size_t len, loff_t *ppos)
{
	struct sbpipe_dev *d = f->private_data;
	size_t need, n, tail, first;

	if (!len)
		return 0;

	/* <= 64 byte: doi du cho cho CA khoi (khong xen ke); lon hon: can >= 1 byte */
	need = len <= SBPIPE_ATOMIC ? len : 1;

	if (sb_lock(d))
		return -ERESTARTSYS;

	while (d->cap - d->count < need) {
		sb_unlock(d);
		if (f->f_flags & O_NONBLOCK)
			return -EAGAIN;
		if (wait_event_interruptible(d->wq, d->cap - READ_ONCE(d->count) >= need))
			return -ERESTARTSYS;
		if (sb_lock(d))
			return -ERESTARTSYS;
	}

	n = min(len, d->cap - d->count);
	tail = (d->head + d->count) % d->cap;
	first = min(n, d->cap - tail);

	if (copy_from_user(d->buf + tail, ubuf, first) ||
	    (n > first && copy_from_user(d->buf, ubuf + first, n - first))) {
		sb_unlock(d);
		return -EFAULT;                     /* count chua doi -> du lieu khong "vao" ring */
	}
	d->count += n;
	sb_unlock(d);

	wake_up_interruptible(&d->rq);
	return n;
}

static __poll_t sbpipe_poll(struct file *f, poll_table *wait)
{
	struct sbpipe_dev *d = f->private_data;
	__poll_t mask = 0;

	poll_wait(f, &d->rq, wait);
	poll_wait(f, &d->wq, wait);

	mutex_lock(&d->lock);
	if (d->count > 0)
		mask |= EPOLLIN | EPOLLRDNORM;
	else if (d->writers == 0)
		mask |= EPOLLHUP;
	if (d->cap - d->count > 0)
		mask |= EPOLLOUT | EPOLLWRNORM;
	mutex_unlock(&d->lock);

	return mask;
}

static const struct file_operations sbpipe_fops = {
	.owner   = THIS_MODULE,     /* rmmod bi tu choi khi con file mo */
	.open    = sbpipe_open,
	.release = sbpipe_release,
	.read    = sbpipe_read,
	.write   = sbpipe_write,
	.poll    = sbpipe_poll,
};

static void sbpipe_destroy(int i)
{
	device_destroy(sb_class, MKDEV(MAJOR(sb_devt), MINOR(sb_devt) + i));
	cdev_del(&devs[i]->cdev);
	kfree(devs[i]->buf);
	kfree(devs[i]);
	devs[i] = NULL;
}

static int __init sbpipe_init(void)
{
	struct device *dev;
	int i, ret;

	if (capacity < SBPIPE_ATOMIC) {
		pr_err("sbpipe: capacity phai >= %d\n", SBPIPE_ATOMIC);
		return -EINVAL;
	}

	ret = alloc_chrdev_region(&sb_devt, 0, SBPIPE_NDEV, "sbpipe");
	if (ret)
		return ret;

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 4, 0)
	sb_class = class_create("sbpipe");
#else
	sb_class = class_create(THIS_MODULE, "sbpipe");
#endif
	if (IS_ERR(sb_class)) {
		ret = PTR_ERR(sb_class);
		goto err_region;
	}

	for (i = 0; i < SBPIPE_NDEV; i++) {
		struct sbpipe_dev *d = kzalloc(sizeof(*d), GFP_KERNEL);

		if (!d) {
			ret = -ENOMEM;
			goto err_devs;
		}
		d->buf = kzalloc(capacity, GFP_KERNEL);
		if (!d->buf) {
			kfree(d);
			ret = -ENOMEM;
			goto err_devs;
		}
		d->cap = capacity;
		mutex_init(&d->lock);
		init_waitqueue_head(&d->rq);
		init_waitqueue_head(&d->wq);
		cdev_init(&d->cdev, &sbpipe_fops);
		d->cdev.owner = THIS_MODULE;

		ret = cdev_add(&d->cdev, MKDEV(MAJOR(sb_devt), MINOR(sb_devt) + i), 1);
		if (ret) {
			kfree(d->buf);
			kfree(d);
			goto err_devs;
		}
		dev = device_create(sb_class, NULL,
				    MKDEV(MAJOR(sb_devt), MINOR(sb_devt) + i), NULL,
				    "sbpipe%d", i);
		if (IS_ERR(dev)) {
			ret = PTR_ERR(dev);
			cdev_del(&d->cdev);
			kfree(d->buf);
			kfree(d);
			goto err_devs;
		}
		devs[i] = d;
	}
	pr_info("sbpipe: loaded, major=%d capacity=%u\n", MAJOR(sb_devt), capacity);
	return 0;

err_devs:
	while (--i >= 0)
		sbpipe_destroy(i);
	class_destroy(sb_class);
err_region:
	unregister_chrdev_region(sb_devt, SBPIPE_NDEV);
	return ret;
}

static void __exit sbpipe_exit(void)
{
	int i;

	for (i = 0; i < SBPIPE_NDEV; i++)
		sbpipe_destroy(i);
	class_destroy(sb_class);
	unregister_chrdev_region(sb_devt, SBPIPE_NDEV);
	pr_info("sbpipe: unloaded\n");
}

module_init(sbpipe_init);
module_exit(sbpipe_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("sbpipe: pipe-like character device");
