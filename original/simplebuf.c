#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/uaccess.h>
#include <linux/minmax.h>
#include <linux/string.h>

#define DRIVER_NAME "simplebuf"
#define NUM_DEVICES 2
#define BUFFER_SIZE 128

struct simplebuf_device {
    struct cdev cdev;
    dev_t devt;

    unsigned char buffer[BUFFER_SIZE];
    size_t data_size;
};

static struct simplebuf_device devices[NUM_DEVICES];

static dev_t first_dev;

static struct class *simplebuf_class;


static int simplebuf_open(struct inode *inode,
                          struct file *filp)
{
    struct simplebuf_device *dev;

    dev = container_of(inode->i_cdev,
                       struct simplebuf_device,
                       cdev);

    filp->private_data = dev;

    return 0;
}


static int simplebuf_release(struct inode *inode,
                             struct file *filp)
{
    filp->private_data = NULL;

    return 0;
}


static ssize_t simplebuf_read(struct file *filp,
                              char __user *buf,
                              size_t count,
                              loff_t *ppos)
{
    struct simplebuf_device *dev = filp->private_data;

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


static ssize_t simplebuf_write(struct file *filp,
                               const char __user *buf,
                               size_t count,
                               loff_t *ppos)
{
    struct simplebuf_device *dev = filp->private_data;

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


static loff_t simplebuf_llseek(struct file *filp,
                               loff_t offset,
                               int whence)
{
    struct simplebuf_device *dev = filp->private_data;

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


static const struct file_operations simplebuf_fops = {

    .owner   = THIS_MODULE,
    .open    = simplebuf_open,
    .release = simplebuf_release,
    .read    = simplebuf_read,
    .write   = simplebuf_write,
    .llseek  = simplebuf_llseek,

};


static void simplebuf_remove_devices(int count)
{
    struct simplebuf_device *dev;

    while (count > 0) {

        count--;

        dev = &devices[count];

        device_destroy(simplebuf_class,
                       dev->devt);

        cdev_del(&dev->cdev);
    }
}


static int __init simplebuf_init(void)
{
    int ret;
    int i;

    struct simplebuf_device *dev;
    struct device *node;

    ret = alloc_chrdev_region(&first_dev,
                              0,
                              NUM_DEVICES,
                              DRIVER_NAME);

    if (ret < 0) {
        pr_err("simplebuf: failed to allocate device numbers\n");
        return ret;
    }

    simplebuf_class = class_create(DRIVER_NAME);

    if (IS_ERR(simplebuf_class)) {

        ret = PTR_ERR(simplebuf_class);

        pr_err("simplebuf: failed to create class\n");

        goto err_unregister;
    }

    for (i = 0; i < NUM_DEVICES; i++) {

        dev = &devices[i];

        dev->devt = MKDEV(MAJOR(first_dev),
                          MINOR(first_dev) + i);

        memset(dev->buffer, 0, BUFFER_SIZE);

        dev->data_size = 0;

        cdev_init(&dev->cdev,
                  &simplebuf_fops);

        dev->cdev.owner = THIS_MODULE;

        ret = cdev_add(&dev->cdev,
                       dev->devt,
                       1);

        if (ret < 0) {

            pr_err("simplebuf: cdev_add failed for device %d\n",
                   i);

            goto err_devices;
        }

        node = device_create(simplebuf_class,
                             NULL,
                             dev->devt,
                             NULL,
                             DRIVER_NAME "%d",
                             i);

        if (IS_ERR(node)) {

            ret = PTR_ERR(node);

            pr_err("simplebuf: device_create failed for device %d\n",
                   i);

            cdev_del(&dev->cdev);

            goto err_devices;
        }

        pr_info("simplebuf: registered simplebuf%d "
                "(major=%u, minor=%u)\n",
                i,
                MAJOR(dev->devt),
                MINOR(dev->devt));
    }

    pr_info("simplebuf: module loaded successfully\n");

    pr_info("simplebuf: number of devices = %d\n",
            NUM_DEVICES);

    pr_info("simplebuf: buffer size = %d bytes\n",
            BUFFER_SIZE);

    return 0;

err_devices:

    simplebuf_remove_devices(i);

    class_destroy(simplebuf_class);

err_unregister:

    unregister_chrdev_region(first_dev,
                             NUM_DEVICES);

    return ret;
}


static void __exit simplebuf_exit(void)
{
    simplebuf_remove_devices(NUM_DEVICES);

    class_destroy(simplebuf_class);

    unregister_chrdev_region(first_dev,
                             NUM_DEVICES);

    pr_info("simplebuf: module unloaded successfully\n");
}


module_init(simplebuf_init);
module_exit(simplebuf_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Lab 5.3 - Two independent character devices");
MODULE_VERSION("1.0");
