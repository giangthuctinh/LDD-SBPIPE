// SPDX-License-Identifier: GPL-2.0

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

#define DRIVER_NAME       "sbpipe"
#define NUM_DEVICES       2
#define SBPIPE_ATOMIC_MAX 64U

// dung luong fifo, co the thay doi khi nap module
static unsigned int capacity = 4096;
module_param(capacity, uint, 0444);
MODULE_PARM_DESC(capacity, "FIFO capacity in bytes per device, minimum 64");

// moi thiet bi co bo dem va mutex rieng
struct sbpipe_device {
    struct cdev cdev;
    dev_t devt;

    unsigned char *buf;
    size_t cap;     // kich thuoc bo dem
    size_t head;    // vi tri ghi tiep theo
    size_t tail;    // vi tri doc tiep theo
    size_t len;     // so byte dang co trong fifo

    struct mutex lock;
};

static struct sbpipe_device devices[NUM_DEVICES];
static dev_t first_dev;
static struct class *sbpipe_class;


static int sbpipe_open(struct inode *inode, struct file *filp)
{
    struct sbpipe_device *dev;

    // lay thiet bi tu cdev
    dev = container_of(inode->i_cdev, struct sbpipe_device, cdev);

    // luu lai de read va write biet dang lam viec voi thiet bi nao
    filp->private_data = dev;

    // mo thiet bi theo kieu stream, khong cho lseek
    return stream_open(inode, filp);
}


static int sbpipe_release(struct inode *inode, struct file *filp)
{
    filp->private_data = NULL;
    return 0;
}


static ssize_t sbpipe_read(struct file *filp, char __user *dst,
                           size_t count, loff_t *ppos)
{
    struct sbpipe_device *dev = filp->private_data;
    size_t n;
    size_t first;
    ssize_t result;

    if (count == 0)
        return 0;

    // khoa mutex truoc khi doc fifo
    if (mutex_lock_interruptible(&dev->lock))
        return -ERESTARTSYS;

    // fifo rong thi tra ve 0, chua xu ly cho du lieu
    if (dev->len == 0) {
        result = 0;
        goto out_unlock;
    }

    // chi doc toi da so byte dang co
    n = min(count, dev->len);

    // so byte doc duoc tu tail den cuoi bo dem
    first = min(n, dev->cap - dev->tail);

    // copy doan dau sang user space
    if (copy_to_user(dst, dev->buf + dev->tail, first)) {
        result = -EFAULT;
        goto out_unlock;
    }

    // neu con du lieu can doc thi quay ve dau bo dem
    if (n > first && copy_to_user(dst + first, dev->buf, n - first)) {
        result = -EFAULT;
        goto out_unlock;
    }

    // cap nhat tail va len sau khi doc thanh cong
    // dung modulo de tail quay ve dau khi het bo dem
    dev->tail = (dev->tail + n) % dev->cap;
    dev->len -= n;
    result = n;

out_unlock:
    mutex_unlock(&dev->lock);
    return result;
}


static ssize_t sbpipe_write(struct file *filp, const char __user *src,
                            size_t count, loff_t *ppos)
{
    struct sbpipe_device *dev = filp->private_data;
    size_t avail;
    size_t n;
    size_t first;
    ssize_t result;

    if (count == 0)
        return 0;

    // khoa mutex truoc khi ghi vao fifo
    if (mutex_lock_interruptible(&dev->lock))
        return -ERESTARTSYS;

    // tinh so byte con trong
    avail = dev->cap - dev->len;

    // ghi <= 64 byte thi phai ghi het hoac khong ghi gi
    // fifo day hoac khong du cho thi tra ve -eagain
    if (avail == 0 || (count <= SBPIPE_ATOMIC_MAX && avail < count)) {
        result = -EAGAIN;
        goto out_unlock;
    }

    // ghi tren 64 byte thi cho phep ghi mot phan
    n = min(count, avail);

    // so byte ghi duoc tu head den cuoi bo dem
    first = min(n, dev->cap - dev->head);

    // copy doan dau tu user space vao bo dem
    if (copy_from_user(dev->buf + dev->head, src, first)) {
        result = -EFAULT;
        goto out_unlock;
    }

    // neu con du lieu can ghi thi quay ve dau bo dem
    if (n > first && copy_from_user(dev->buf, src + first, n - first)) {
        result = -EFAULT;
        goto out_unlock;
    }

    // cap nhat head va len sau khi ghi thanh cong
    // dung modulo de head khong vuot khoi bo dem
    dev->head = (dev->head + n) % dev->cap;
    dev->len += n;
    result = n;

out_unlock:
    mutex_unlock(&dev->lock);
    return result;
}


// cac ham xu ly cua driver
static const struct file_operations sbpipe_fops = {
    .owner   = THIS_MODULE,
    .open    = sbpipe_open,
    .release = sbpipe_release,
    .read    = sbpipe_read,
    .write   = sbpipe_write,
};


// giai phong cac thiet bi da dang ky
static void sbpipe_remove_devices(int count)
{
    while (count > 0) {
        struct sbpipe_device *dev = &devices[--count];

        // xoa device node, cdev va giai phong bo dem
        device_destroy(sbpipe_class, dev->devt);
        cdev_del(&dev->cdev);
        kvfree(dev->buf);
    }
}


static int __init sbpipe_init(void)
{
    struct sbpipe_device *dev;
    struct device *node;
    int ret;
    int i;

    // bo dem phai co it nhat 64 byte
    if (capacity < SBPIPE_ATOMIC_MAX) {
        pr_err("sbpipe: capacity must be at least %u bytes\n",
               SBPIPE_ATOMIC_MAX);
        return -EINVAL;
    }

    // cap phat major va 2 minor
    ret = alloc_chrdev_region(&first_dev, 0, NUM_DEVICES, DRIVER_NAME);
    if (ret)
        return ret;

    // tao class cho cac thiet bi
    sbpipe_class = class_create(DRIVER_NAME);
    if (IS_ERR(sbpipe_class)) {
        ret = PTR_ERR(sbpipe_class);
        goto err_unregister;
    }

    // khoi tao tung thiet bi
    for (i = 0; i < NUM_DEVICES; i++) {
        dev = &devices[i];

        // cung major nhung khac minor
        dev->devt = MKDEV(MAJOR(first_dev), MINOR(first_dev) + i);

        // khoi tao fifo rong va mutex rieng
        dev->cap = capacity;
        dev->head = 0;
        dev->tail = 0;
        dev->len = 0;
        mutex_init(&dev->lock);

        // cap phat bo dem rieng cho moi thiet bi
        dev->buf = kvmalloc(dev->cap, GFP_KERNEL);
        if (!dev->buf) {
            ret = -ENOMEM;
            goto err_devices;
        }

        // gan cac ham xu ly cho cdev
        cdev_init(&dev->cdev, &sbpipe_fops);
        dev->cdev.owner = THIS_MODULE;

        // dang ky cdev
        ret = cdev_add(&dev->cdev, dev->devt, 1);
        if (ret)
            goto err_free_buf;

        // tao /dev/sbpipe0 va /dev/sbpipe1
        node = device_create(sbpipe_class, NULL, dev->devt, NULL,
                             DRIVER_NAME "%d", i);
        if (IS_ERR(node)) {
            ret = PTR_ERR(node);
            goto err_del_cdev;
        }

        pr_info("sbpipe: registered sbpipe%d (major=%u, minor=%u, capacity=%zu)\n",
                i, MAJOR(dev->devt), MINOR(dev->devt), dev->cap);
    }

    pr_info("sbpipe: module loaded successfully\n");
    return 0;

// neu loi thi giai phong theo thu tu nguoc lai
err_del_cdev:
    cdev_del(&dev->cdev);

err_free_buf:
    kvfree(dev->buf);

err_devices:
    // xoa cac thiet bi da tao truoc do
    sbpipe_remove_devices(i);
    class_destroy(sbpipe_class);

err_unregister:
    unregister_chrdev_region(first_dev, NUM_DEVICES);
    return ret;
}


static void __exit sbpipe_exit(void)
{
    // giai phong tai nguyen khi go module
    sbpipe_remove_devices(NUM_DEVICES);
    class_destroy(sbpipe_class);
    unregister_chrdev_region(first_dev, NUM_DEVICES);

    pr_info("sbpipe: module unloaded successfully\n");
}


module_init(sbpipe_init);
module_exit(sbpipe_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Two independent byte-stream FIFO character devices");
MODULE_VERSION("0.6");
