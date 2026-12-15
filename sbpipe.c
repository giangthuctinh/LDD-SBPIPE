#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/uaccess.h>
#include <linux/minmax.h>
#include <linux/string.h>

#define DRIVER_NAME "sbpipe"
#define NUM_DEVICES 2
#define BUFFER_SIZE 128

struct sbpipe_device {
    struct cdev cdev;
    dev_t devt;

    unsigned char buffer[BUFFER_SIZE];
    size_t data_size;
};

static struct sbpipe_device devices[NUM_DEVICES];

static dev_t first_dev;

static struct class *sbpipe_class;


static int sbpipe_open(struct inode *inode,
                          struct file *filp)
{
    struct sbpipe_device *dev;

    dev = container_of(inode->i_cdev,
                       struct sbpipe_device,
                       cdev);

    filp->private_data = dev;

    return 0;
}


static int sbpipe_release(struct inode *inode,
                             struct file *filp)
{
    filp->private_data = NULL;

    return 0;
}


static ssize_t sbpipe_read(struct file *filp,
                              char __user *buf,
                              size_t count,
                              loff_t *ppos)
{
    struct sbpipe_device *dev = filp->private_data;

    size_t available;
    size_t not_copied;
    size_t copied;

    if (count == 0)
        return 0;

    if (*ppos < 0 || *ppos > (loff_t)BUFFER_SIZE)
        return -EINVAL;

    if (*ppos >= (loff_t)dev->data_size)
        return 0;

    available = dev->data_size - (size_t)*ppos;

    count = min(count, available);

    not_copied = copy_to_user(buf,
                              dev->buffer + (size_t)*ppos,
                              count);

    copied = count - not_copied;

    if (copied == 0)
        return -EFAULT;

    *ppos += copied;

    return copied;
}


static ssize_t sbpipe_write(struct file *filp,
                               const char __user *buf,
                               size_t count,
                               loff_t *ppos)
{
    struct sbpipe_device *dev = filp->private_data;

    unsigned char temp[BUFFER_SIZE];

    size_t available;
    size_t not_copied;
    size_t copied;

    if (count == 0)
        return 0;

    if (*ppos < 0 || *ppos > (loff_t)BUFFER_SIZE)
        return -EINVAL;

    if (*ppos == (loff_t)BUFFER_SIZE)
        return -ENOSPC;

    available = BUFFER_SIZE - (size_t)*ppos;

    count = min(count, available);

    not_copied = copy_from_user(temp, buf, count);

    copied = count - not_copied;

    if (copied == 0)
        return -EFAULT;

    memcpy(dev->buffer + (size_t)*ppos,
           temp,
           copied);

    *ppos += copied;

    dev->data_size = max(dev->data_size,
                         (size_t)*ppos);

    return copied;
}


static loff_t sbpipe_llseek(struct file *filp,
                               loff_t offset,
                               int whence)
{
    struct sbpipe_device *dev = filp->private_data;

    loff_t base;
    loff_t new_pos;

    switch (whence) {

    case SEEK_SET:
        base = 0;
        break;

    case SEEK_CUR:
        base = filp->f_pos;
        break;

    case SEEK_END:
        base = (loff_t)dev->data_size;
        break;

    default:
        return -EINVAL;
    }

    if (offset < -base ||
        offset > (loff_t)dev->data_size - base)
        return -EINVAL;

    new_pos = base + offset;

    filp->f_pos = new_pos;

    return new_pos;
}


static const struct file_operations sbpipe_fops = {

    .owner   = THIS_MODULE,
    .open    = sbpipe_open,
    .release = sbpipe_release,
    .read    = sbpipe_read,
    .write   = sbpipe_write,
    .llseek  = sbpipe_llseek,

};


static void sbpipe_remove_devices(int count)
{
    struct sbpipe_device *dev;

    while (count > 0) {

        count--;

        dev = &devices[count];

        device_destroy(sbpipe_class,
                       dev->devt);

        cdev_del(&dev->cdev);
    }
}


static int __init sbpipe_init(void)
{
    int ret;
    int i;

    struct sbpipe_device *dev;
    struct device *node;

    ret = alloc_chrdev_region(&first_dev,
                              0,
                              NUM_DEVICES,
                              DRIVER_NAME);

    if (ret < 0) {
        pr_err("sbpipe: failed to allocate device numbers\n");
        return ret;
    }

    sbpipe_class = class_create(DRIVER_NAME);

    if (IS_ERR(sbpipe_class)) {

        ret = PTR_ERR(sbpipe_class);

        pr_err("sbpipe: failed to create class\n");

        goto err_unregister;
    }

    for (i = 0; i < NUM_DEVICES; i++) {

        dev = &devices[i];

        dev->devt = MKDEV(MAJOR(first_dev),
                          MINOR(first_dev) + i);

        memset(dev->buffer, 0, BUFFER_SIZE);

        dev->data_size = 0;

        cdev_init(&dev->cdev,
                  &sbpipe_fops);

        dev->cdev.owner = THIS_MODULE;

        ret = cdev_add(&dev->cdev,
                       dev->devt,
                       1);

        if (ret < 0) {

            pr_err("sbpipe: cdev_add failed for device %d\n",
                   i);

            goto err_devices;
        }

        node = device_create(sbpipe_class,
                             NULL,
                             dev->devt,
                             NULL,
                             DRIVER_NAME "%d",
                             i);

        if (IS_ERR(node)) {

            ret = PTR_ERR(node);

            pr_err("sbpipe: device_create failed for device %d\n",
                   i);

            cdev_del(&dev->cdev);

            goto err_devices;
        }

        pr_info("sbpipe: registered sbpipe%d "
                "(major=%u, minor=%u)\n",
                i,
                MAJOR(dev->devt),
                MINOR(dev->devt));
    }

    pr_info("sbpipe: module loaded successfully\n");

    pr_info("sbpipe: number of devices = %d\n",
            NUM_DEVICES);

    pr_info("sbpipe: buffer size = %d bytes\n",
            BUFFER_SIZE);

    return 0;

err_devices:

    sbpipe_remove_devices(i);

    class_destroy(sbpipe_class);

err_unregister:

    unregister_chrdev_region(first_dev,
                             NUM_DEVICES);

    return ret;
}


static void __exit sbpipe_exit(void)
{
    sbpipe_remove_devices(NUM_DEVICES);

    class_destroy(sbpipe_class);

    unregister_chrdev_region(first_dev,
                             NUM_DEVICES);

    pr_info("sbpipe: module unloaded successfully\n");
}


module_init(sbpipe_init);
module_exit(sbpipe_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Lab 5.3 - Two independent character devices");
MODULE_VERSION("1.0");
