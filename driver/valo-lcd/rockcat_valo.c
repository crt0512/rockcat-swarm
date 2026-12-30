// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * the LCD of the ROCCAT Valo (1e7d:3201)
 *
 * The keyboard wants its text in a request for interface 3. It has no interface 3, so the kernel lets no program send that and it takes a
 * driver. This one does nothing but that: /dev/valo_lcdN takes the 104 bytes of the text (docs/protocol/valo.md) and passes them on. There is
 * no way to send the keyboard anything else through it, some of its other commands wipe the flash.
 * Keys, media keys and hidraw work the way they do without it.
 */
#include <linux/delay.h>
#include <linux/hid.h>
#include <linux/idr.h>
#include <linux/kref.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/usb.h>

#define VALO_VENDOR	0x1e7d
#define VALO_PRODUCT	0x3201
#define VALO_TEXT	104	/* 2 rows, each a number and 3 x (which one, 16 characters) */
#define VALO_BLOCK	64
#define VALO_PAUSE_MS	100

struct valo {
	struct kref ref;
	struct mutex lock;	/* hdev, and one text at a time */
	struct hid_device *hdev;	/* NULL once its unplugged, somebody may still have the file open */
	struct miscdevice misc;
	int id;
	char name[16];
};

static DEFINE_IDA(valo_ids);

static void valo_free(struct kref *ref)
{
	struct valo *v = container_of(ref, struct valo, ref);

	ida_free(&valo_ids, v->id);
	kfree(v);
}

static int valo_open(struct inode *inode, struct file *file)
{
	/* misc_open holds its lock around this and misc_deregister wants the same one, so v is still there */
	struct valo *v = container_of(file->private_data, struct valo, misc);

	kref_get(&v->ref);
	file->private_data = v;
	return nonseekable_open(inode, file);
}

static int valo_release(struct inode *inode, struct file *file)
{
	struct valo *v = file->private_data;

	kref_put(&v->ref, valo_free);
	return 0;
}

static ssize_t valo_write(struct file *file, const char __user *buf, size_t count, loff_t *pos)
{
	struct valo *v = file->private_data;
	struct usb_device *usb;
	int at, r;
	u8 *text;

	if (count != VALO_TEXT)
		return -EINVAL;
	text = memdup_user(buf, count);
	if (IS_ERR(text))
		return PTR_ERR(text);

	r = mutex_lock_interruptible(&v->lock);
	if (r)
		goto out;
	if (!v->hdev) {
		r = -ENODEV;
		goto unlock;
	}
	r = hid_hw_power(v->hdev, PM_HINT_FULLON);
	if (r < 0)
		goto unlock;
	usb = interface_to_usbdev(to_usb_interface(v->hdev->dev.parent));
	for (at = 0; at < VALO_TEXT; at += VALO_BLOCK) {
		r = usb_control_msg_send(usb, 0, HID_REQ_SET_REPORT, USB_DIR_OUT | USB_TYPE_CLASS | USB_RECIP_INTERFACE,
					 0x5b00 | (at / VALO_BLOCK + 1), 3, text + at, min(VALO_BLOCK, VALO_TEXT - at), 1000, GFP_KERNEL);
		if (r)
			break;
		/* it looks at the number of the block after it is done with something else. the next request would overwrite that, even one that only asks */
		msleep(VALO_PAUSE_MS);
	}
	hid_hw_power(v->hdev, PM_HINT_NORMAL);
unlock:
	mutex_unlock(&v->lock);
out:
	kfree(text);
	return r ? r : count;
}

static const struct file_operations valo_fops = {
	.owner = THIS_MODULE,
	.open = valo_open,
	.release = valo_release,
	.write = valo_write,
};

static int valo_add_lcd(struct hid_device *hdev)
{
	struct valo *v = kzalloc(sizeof(*v), GFP_KERNEL);
	int r;

	if (!v)
		return -ENOMEM;
	v->id = ida_alloc(&valo_ids, GFP_KERNEL);
	if (v->id < 0) {
		r = v->id;
		kfree(v);
		return r;
	}
	kref_init(&v->ref);
	mutex_init(&v->lock);
	v->hdev = hdev;
	snprintf(v->name, sizeof(v->name), "valo_lcd%d", v->id);
	v->misc.minor = MISC_DYNAMIC_MINOR;
	v->misc.name = v->name;
	v->misc.fops = &valo_fops;
	v->misc.parent = &hdev->dev;
	r = misc_register(&v->misc);
	if (r) {
		kref_put(&v->ref, valo_free);
		return r;
	}
	hid_set_drvdata(hdev, v);
	return 0;
}

static int valo_probe(struct hid_device *hdev, const struct hid_device_id *id)
{
	int r;

	if (!hid_is_usb(hdev))
		return -EINVAL;
	hid_set_drvdata(hdev, NULL);
	r = hid_parse(hdev);
	if (!r)
		r = hid_hw_start(hdev, HID_CONNECT_DEFAULT);
	if (r)
		return r;
	/* interface 1 is the one with the keys and the events. rockcat borrows interface 0 now and then, a file there would come and go */
	if (to_usb_interface(hdev->dev.parent)->cur_altsetting->desc.bInterfaceNumber == 1) {
		r = valo_add_lcd(hdev);
		if (r)
			hid_warn(hdev, "no lcd, error %d. the keyboard works without it\n", r);
	}
	return 0;
}

static void valo_remove(struct hid_device *hdev)
{
	struct valo *v = hid_get_drvdata(hdev);

	if (v) {
		misc_deregister(&v->misc);
		mutex_lock(&v->lock);
		v->hdev = NULL;
		mutex_unlock(&v->lock);
	}
	hid_hw_stop(hdev);
	if (v)
		kref_put(&v->ref, valo_free);
}

static const struct hid_device_id valo_devices[] = {
	{ HID_USB_DEVICE(VALO_VENDOR, VALO_PRODUCT) },
	{ }
};
MODULE_DEVICE_TABLE(hid, valo_devices);

static struct hid_driver valo_driver = {
	.name = "rockcat_valo",
	.id_table = valo_devices,
	.probe = valo_probe,
	.remove = valo_remove,
};
module_hid_driver(valo_driver);

MODULE_DESCRIPTION("LCD of the ROCCAT Valo keyboard");
MODULE_AUTHOR("rockcat-swarm");
MODULE_LICENSE("GPL");
