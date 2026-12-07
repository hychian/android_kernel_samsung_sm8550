// SPDX-License-Identifier: GPL-2.0
/*
 * K250A power/misc platform driver (snvm_plat) for the Galaxy Tab S9+ (SM-X810).
 *
 * On the X810 the K250A secure element is reached through the SPU; the kernel
 * only exposes /dev/k250a so that userspace (libhwvault/hermesd) can power the
 * part on while it holds the node open. Reimplemented after the behaviour of
 * the stock snvm_plat.ko (X810XXS6EZI2): platform device
 * "sec_k250a_platform_misc", optional "1p8_pvdd" supply, single opener.
 */
#include <linux/delay.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/regulator/consumer.h>
#include <linux/version.h>

#define TAG "[star-k250a] : "

struct k250a_plat {
	struct regulator *vdd;
	struct mutex platform_lock;
	bool opened;
	bool powered;
};

static struct k250a_plat *g_k250a;

static int k250a_poweron(struct k250a_plat *k)
{
	int ret;

	if (!k->vdd) {
		pr_err(TAG "%s VDD is not ready\n", __func__);
		return 0;
	}
	/* regulator_enable() is refcounted: only track our own reference */
	if (k->powered) {
		pr_info(TAG "%s power is already on\n", __func__);
		return 0;
	}
	ret = regulator_enable(k->vdd);
	if (ret) {
		pr_err(TAG "%s - enable failed, ret=%d\n", __func__, ret);
		return ret;
	}
	/* same settle time as the stock snvm_plat: the K250A boots before TZ talks I2C */
	msleep(20);
	k->powered = true;
	return 0;
}

static void k250a_poweroff(struct k250a_plat *k)
{
	int ret;

	if (!k->vdd || !k->powered) {
		pr_info(TAG "%s power is already off\n", __func__);
		return;
	}
	ret = regulator_disable(k->vdd);
	if (ret)
		pr_err(TAG "%s - disable failed, ret=%d\n", __func__, ret);
	usleep_range(15000, 20000);
	k->powered = false;
}

static int k250a_dev_open(struct inode *inode, struct file *filp)
{
	struct k250a_plat *k = g_k250a;
	int ret;

	mutex_lock(&k->platform_lock);
	if (k->opened) {
		pr_err(TAG "%s already opened\n", __func__);
		mutex_unlock(&k->platform_lock);
		return -EBUSY;
	}
	ret = k250a_poweron(k);
	if (!ret)
		k->opened = true;
	mutex_unlock(&k->platform_lock);
	return ret;
}

static int k250a_dev_release(struct inode *inode, struct file *filp)
{
	struct k250a_plat *k = g_k250a;

	mutex_lock(&k->platform_lock);
	if (!k->opened)
		pr_err(TAG "%s already closed\n", __func__);
	k250a_poweroff(k);
	k->opened = false;
	mutex_unlock(&k->platform_lock);
	return 0;
}

static const struct file_operations k250a_dev_fops = {
	.owner = THIS_MODULE,
	.open = k250a_dev_open,
	.release = k250a_dev_release,
};

static struct miscdevice k250a_misc_device = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "k250a",
	.fops = &k250a_dev_fops,
};

static int k250a_platform_probe(struct platform_device *pdev)
{
	struct k250a_plat *k;
	int ret;

	k = devm_kzalloc(&pdev->dev, sizeof(*k), GFP_KERNEL);
	if (!k) {
		pr_err(TAG "%s failed to allocate memory\n", __func__);
		return -ENOMEM;
	}
	k->vdd = devm_regulator_get_optional(&pdev->dev, "1p8_pvdd");
	if (IS_ERR(k->vdd)) {
		if (PTR_ERR(k->vdd) == -EPROBE_DEFER) {
			pr_err(TAG "%s EPROBE_DEFER\n", __func__);
			return -EPROBE_DEFER;
		}
		pr_err(TAG "%s - 1p8_pvdd can not be used\n", __func__);
		k->vdd = NULL;
	} else {
		pr_info(TAG "%s: regulator_get success\n", __func__);
	}
	mutex_init(&k->platform_lock);
	g_k250a = k;

	ret = misc_register(&k250a_misc_device);
	if (ret) {
		pr_err(TAG "misc_register failed! %d\n", ret);
		g_k250a = NULL;
		return ret;
	}
	pr_info(TAG "%s: finished...\n", __func__);
	return 0;
}

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 1, 0)
static void k250a_platform_remove(struct platform_device *pdev)
#else
static int k250a_platform_remove(struct platform_device *pdev)
#endif
{
	misc_deregister(&k250a_misc_device);
	if (g_k250a)
		k250a_poweroff(g_k250a);
	g_k250a = NULL;
#if LINUX_VERSION_CODE < KERNEL_VERSION(6, 1, 0)
	return 0;
#endif
}

static const struct of_device_id k250a_platform_match_table[] = {
	{ .compatible = "sec_k250a_platform_misc", },
	{},
};
MODULE_DEVICE_TABLE(of, k250a_platform_match_table);

static struct platform_driver k250a_platform_driver = {
	.driver = {
		.name = "k250a_platform_misc",
		.owner = THIS_MODULE,
		.of_match_table = k250a_platform_match_table,
	},
	.probe = k250a_platform_probe,
	.remove = k250a_platform_remove,
};
module_platform_driver(k250a_platform_driver);

MODULE_AUTHOR("Sec");
MODULE_DESCRIPTION("K250A driver");
MODULE_LICENSE("GPL");
