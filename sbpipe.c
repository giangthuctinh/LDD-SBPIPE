// SPDX-License-Identifier: GPL-2.0
#include <linux/poll.h>
#include <linux/module.h>
#include <linux/init.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/err.h>
#include <linux/minmax.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/wait.h>

#define DRIVER_NAME "sbpipe"
#define NUM_DEVICES 2
#define SBPIPE_ATOMIC_MAX 64U

static unsigned int capacity = 4096;
module_param(capacity, uint, 0444);
MODULE_PARM_DESC(capacity, "FIFO capacity in bytes per device, minimum 64");

struct sbpipe_device {
	struct cdev cdev;
	dev_t devt;

	unsigned char *buf;
	unsigned char *stage;
	size_t cap;
	size_t head;
	size_t tail;
	size_t len;

	struct mutex lock;
	wait_queue_head_t read_q;
	wait_queue_head_t write_q;
	unsigned int num_writers;
};

static struct sbpipe_device devices[NUM_DEVICES];
static dev_t first_dev;
static struct class *sbpipe_class;

static int sbpipe_open(struct inode *inode, struct file *filp)
{
	struct sbpipe_device *dev;
	int ret;

	ret = stream_open(inode, filp);
	if (ret)
		return ret;

	dev = container_of(inode->i_cdev, struct sbpipe_device, cdev);
	filp->private_data = dev;

	if (filp->f_mode & FMODE_WRITE) {
		mutex_lock(&dev->lock);
		WRITE_ONCE(dev->num_writers, dev->num_writers + 1);
		mutex_unlock(&dev->lock);
	}

	return 0;
}

static int sbpipe_release(struct inode *inode, struct file *filp)
{
	struct sbpipe_device *dev = filp->private_data;
	bool last_writer;

	if (filp->f_mode & FMODE_WRITE) {
		mutex_lock(&dev->lock);
		WRITE_ONCE(dev->num_writers, dev->num_writers - 1);
		last_writer = dev->num_writers == 0;
		mutex_unlock(&dev->lock);

		// writer cuoi dong thi danh thuc tat ca reader dang cho
		if (last_writer)
			wake_up_interruptible_all(&dev->read_q);
	}

	return 0;
}

static ssize_t sbpipe_read(struct file *filp, char __user *dst,
			   size_t count, loff_t *ppos)
{
	struct sbpipe_device *dev = filp->private_data;
	size_t n, first;
	int ret;

	if (!count)
		return 0;

	for (;;) {
		if (mutex_lock_interruptible(&dev->lock))
			return -ERESTARTSYS;

		if (dev->len)
			break;

		if (!dev->num_writers) {
			mutex_unlock(&dev->lock);
			return 0;
		}

		mutex_unlock(&dev->lock);
		if (READ_ONCE(filp->f_flags) & O_NONBLOCK)
			return -EAGAIN;

		// nha khoa truoc khi ngu, khi day thi kiem tra lai
		ret = wait_event_interruptible(dev->read_q,
				READ_ONCE(dev->len) > 0 ||
				READ_ONCE(dev->num_writers) == 0);
		if (ret)
			return ret;
	}

	n = min(count, dev->len);
	first = min(n, dev->cap - dev->tail);

	if (copy_to_user(dst, dev->buf + dev->tail, first) ||
	    (n > first && copy_to_user(dst + first, dev->buf, n - first))) {
		mutex_unlock(&dev->lock);
		return -EFAULT;
	}

	dev->tail = (dev->tail + n) % dev->cap;
	WRITE_ONCE(dev->len, dev->len - n);
	mutex_unlock(&dev->lock);

	wake_up_interruptible(&dev->write_q);
	return n;
}

static ssize_t sbpipe_write(struct file *filp, const char __user *src,
			    size_t count, loff_t *ppos)
{
	struct sbpipe_device *dev = filp->private_data;
	size_t need, n, first;
	int ret;

	if (!count)
		return 0;

	// lenh ghi ngan cho du cho de ghi tron yeu cau
	need = count <= SBPIPE_ATOMIC_MAX ? count : 1;

	for (;;) {
		if (mutex_lock_interruptible(&dev->lock))
			return -ERESTARTSYS;

		if (dev->cap - dev->len >= need)
			break;

		mutex_unlock(&dev->lock);
		if (READ_ONCE(filp->f_flags) & O_NONBLOCK)
			return -EAGAIN;

		ret = wait_event_interruptible(dev->write_q,
				dev->cap - READ_ONCE(dev->len) >= need);
		if (ret)
			return ret;
	}

		n = min(count, dev->cap - dev->len);

	// chep vao vung tam truoc khi sua fifo
	if (copy_from_user(dev->stage, src, n)) {
		mutex_unlock(&dev->lock);
		return -EFAULT;
	}

	first = min(n, dev->cap - dev->head);
	memcpy(dev->buf + dev->head, dev->stage, first);

	if (n > first)
		memcpy(dev->buf, dev->stage + first, n - first);

	dev->head = (dev->head + n) % dev->cap;
	WRITE_ONCE(dev->len, dev->len + n);
	mutex_unlock(&dev->lock);

	wake_up_interruptible(&dev->read_q);
	return n;
}
static __poll_t sbpipe_poll(struct file *filp, poll_table *wait)
{
	struct sbpipe_device *dev = filp->private_data;
	__poll_t mask = 0;

	// dang ky hang doi truoc khi kiem tra trang thai fifo
	if (filp->f_mode & FMODE_READ)
		poll_wait(filp, &dev->read_q, wait);

	if (filp->f_mode & FMODE_WRITE)
		poll_wait(filp, &dev->write_q, wait);

	mutex_lock(&dev->lock);

	if (filp->f_mode & FMODE_READ) {
		if (dev->len > 0)
			mask |= EPOLLIN | EPOLLRDNORM;

		// bao het writer ke ca khi fifo van con du lieu
		if (dev->num_writers == 0)
			mask |= EPOLLHUP;
	}

	if ((filp->f_mode & FMODE_WRITE) && dev->len < dev->cap)
		mask |= EPOLLOUT | EPOLLWRNORM;

	mutex_unlock(&dev->lock);
	return mask;
}
static const struct file_operations sbpipe_fops = {
	.owner   = THIS_MODULE,
	.open    = sbpipe_open,
	.release = sbpipe_release,
	.read    = sbpipe_read,
	.write   = sbpipe_write,
	.poll    = sbpipe_poll,
};

static void sbpipe_remove_devices(int count)
{
	while (count > 0) {
		struct sbpipe_device *dev = &devices[--count];

		device_destroy(sbpipe_class, dev->devt);
		cdev_del(&dev->cdev);
		kvfree(dev->stage);
		kvfree(dev->buf);
	}
}

static int __init sbpipe_init(void)
{
	struct sbpipe_device *dev;
	struct device *node;
	int ret, i;

	if (capacity < SBPIPE_ATOMIC_MAX)
		return -EINVAL;

	ret = alloc_chrdev_region(&first_dev, 0, NUM_DEVICES, DRIVER_NAME);
	if (ret)
		return ret;

	sbpipe_class = class_create(DRIVER_NAME);
	if (IS_ERR(sbpipe_class)) {
		ret = PTR_ERR(sbpipe_class);
		goto err_unregister;
	}

	for (i = 0; i < NUM_DEVICES; i++) {
		dev = &devices[i];
		dev->devt = MKDEV(MAJOR(first_dev), MINOR(first_dev) + i);
		dev->cap = capacity;
		dev->head = 0;
		dev->tail = 0;
		WRITE_ONCE(dev->len, 0);
		WRITE_ONCE(dev->num_writers, 0);

		mutex_init(&dev->lock);
		init_waitqueue_head(&dev->read_q);
		init_waitqueue_head(&dev->write_q);

		dev->buf = kvmalloc(dev->cap, GFP_KERNEL);
		if (!dev->buf) {
			ret = -ENOMEM;
			goto err_devices;
		}
		// cap phat bo dem tam cho duong ghi
		dev->stage = kvmalloc(dev->cap, GFP_KERNEL);
		if (!dev->stage) {
			ret = -ENOMEM;
			goto err_free_buf;
		}

		cdev_init(&dev->cdev, &sbpipe_fops);
		dev->cdev.owner = THIS_MODULE;

		ret = cdev_add(&dev->cdev, dev->devt, 1);
		if (ret)
			goto err_free_stage;

		node = device_create(sbpipe_class, NULL, dev->devt, NULL,
				     DRIVER_NAME "%d", i);
		if (IS_ERR(node)) {
			ret = PTR_ERR(node);
			goto err_del_cdev;
		}
	}

	pr_info("sbpipe: module loaded, capacity=%u bytes per device\n",
		capacity);
	return 0;

err_del_cdev:
	cdev_del(&dev->cdev);
err_free_stage:
	kvfree(dev->stage);
err_free_buf:
	kvfree(dev->buf);
err_devices:
	sbpipe_remove_devices(i);
	class_destroy(sbpipe_class);
err_unregister:
	unregister_chrdev_region(first_dev, NUM_DEVICES);
	return ret;
}

static void __exit sbpipe_exit(void)
{
	sbpipe_remove_devices(NUM_DEVICES);
	class_destroy(sbpipe_class);
	unregister_chrdev_region(first_dev, NUM_DEVICES);
	pr_info("sbpipe: module unloaded successfully\n");
}

module_init(sbpipe_init);
module_exit(sbpipe_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Two independent blocking FIFO character devices");
MODULE_VERSION("0.9");
