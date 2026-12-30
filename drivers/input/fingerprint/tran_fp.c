// SPDX-License-Identifier: GPL-2.0-only
/*
 * FocalTech FT93xx fingerprint sensor as wired on the Infinix X666
 *
 * The trusted application drives the SPI controller itself to read images.
 * This driver identifies the chip once, then owns its supply, reset line,
 * interrupt and the SPI clock on behalf of the vendor HAL.
 */

#include <linux/compat.h>
#include <linux/delay.h>
#include <linux/err.h>
#include <linux/fb.h>
#include <linux/fs.h>
#include <linux/input.h>
#include <linux/interrupt.h>
#include <linux/kobject.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/notifier.h>
#include <linux/of.h>
#include <linux/pinctrl/consumer.h>
#include <linux/pm_wakeup.h>
#include <linux/regulator/consumer.h>
#include <linux/slab.h>
#include <linux/spi/spi.h>
#include <linux/sysfs.h>
#include <linux/uaccess.h>
#include <linux/workqueue.h>

#define TRAN_FP_SUPPLY_UV	3000000
#define TRAN_FP_PROBE_HZ	1000000
#define TRAN_FP_MAX_HZ		4000000
#define TRAN_FP_RESET_LOW_US	5000
#define TRAN_FP_RESET_HIGH_US	3000
#define TRAN_FP_EVENT_WAKE_MS	2000
#define TRAN_FP_XFER_MAX	16
#define TRAN_FP_ID_TRIES	2
/* No name in input-event-codes.h; the vendor key layout expects it. */
#define TRAN_FP_KEY_VENDOR	198

#define FF_VERSION		"v2.1.1-20230421"
#define FF_VERSION_LEN		32

struct ff_key_event {
	__s32 code;
	__s32 value;
};

/* Layout fixed by the vendor HAL. */
struct ff_config {
	__u8 enable_fasync;
	__u8 pad0[3];
	__s32 keycodes[8];
	__u8 enable_spidev;
	__u8 pad1[3];
	__s32 spidev_bus;
	__s32 spidev_cs;
	__u8 spidev_params[32];
	__s32 log_level;
	__u8 logcat_driver;
	__u8 pad2[3];
};

#define FF_IOC_INIT_DRIVER	_IO('f', 0x00)
#define FF_IOC_FREE_DRIVER	_IO('f', 0x01)
#define FF_IOC_RESET_DEVICE	_IO('f', 0x02)
#define FF_IOC_ENABLE_IRQ	_IO('f', 0x03)
#define FF_IOC_DISABLE_IRQ	_IO('f', 0x04)
#define FF_IOC_ENABLE_SPI_CLK	_IO('f', 0x05)
#define FF_IOC_DISABLE_SPI_CLK	_IO('f', 0x06)
#define FF_IOC_ENABLE_POWER	_IO('f', 0x07)
#define FF_IOC_DISABLE_POWER	_IO('f', 0x08)
#define FF_IOC_REPORT_KEY_EVENT	_IOW('f', 0x09, struct ff_key_event)
#define FF_IOC_SYNC_CONFIG	_IOWR('f', 0x0a, struct ff_config)
/* The size field says one byte, but the HAL passes a 32 byte buffer. */
#define FF_IOC_GET_VERSION	_IOR('f', 0x0b, __u8)

struct tran_fp {
	struct spi_device *spi;
	struct regulator *vdd;
	struct pinctrl *pinctrl;
	struct pinctrl_state *reset_high;
	struct pinctrl_state *reset_low;
	struct pinctrl_state *irq_active;
	struct input_dev *input;
	struct wakeup_source *ws;
	struct miscdevice misc;
	struct kobject *kobj;
	struct notifier_block fb_nb;
	struct work_struct event_work;
	struct fasync_struct *fasync;

	/* Serialises the ioctls and protects the state below. */
	struct mutex lock;
	struct ff_config config;
	bool powered;
	bool clk_on;
	bool irq_requested;
	bool irq_on;
	bool fb_registered;

	/* DMA-safe transfer buffers, used only while probing. */
	u8 tx[TRAN_FP_XFER_MAX] ____cacheline_aligned;
	u8 rx[TRAN_FP_XFER_MAX] ____cacheline_aligned;
};

/* spi-mt65xx-dev.c exports these without a header. */
extern void mt_spi_enable_master_clk(struct spi_device *spidev);
extern void mt_spi_disable_master_clk(struct spi_device *spidev);

static int tran_fp_power(struct tran_fp *fp, bool on)
{
	int ret;

	if (fp->powered == on)
		return 0;

	ret = on ? regulator_enable(fp->vdd) : regulator_disable(fp->vdd);
	if (ret) {
		dev_err(&fp->spi->dev, "supply %s failed: %d\n",
			on ? "enable" : "disable", ret);
		return ret;
	}
	fp->powered = on;
	return 0;
}

static void tran_fp_clk(struct tran_fp *fp, bool on)
{
	if (fp->clk_on == on)
		return;

	if (on)
		mt_spi_enable_master_clk(fp->spi);
	else
		mt_spi_disable_master_clk(fp->spi);
	fp->clk_on = on;
}

static void tran_fp_irq_set(struct tran_fp *fp, bool on)
{
	if (!fp->irq_requested || fp->irq_on == on)
		return;

	if (on)
		enable_irq(fp->spi->irq);
	else
		disable_irq_nosync(fp->spi->irq);
	fp->irq_on = on;
}

static int tran_fp_reset(struct tran_fp *fp)
{
	int ret;

	ret = pinctrl_select_state(fp->pinctrl, fp->reset_low);
	if (ret)
		goto err;
	usleep_range(TRAN_FP_RESET_LOW_US, TRAN_FP_RESET_LOW_US + 500);

	ret = pinctrl_select_state(fp->pinctrl, fp->reset_high);
	if (ret)
		goto err;
	usleep_range(TRAN_FP_RESET_HIGH_US, TRAN_FP_RESET_HIGH_US + 500);
	return 0;

err:
	dev_err(&fp->spi->dev, "cannot drive the reset pin: %d\n", ret);
	return ret;
}

static int tran_fp_xfer(struct tran_fp *fp, const u8 *cmd, size_t cmd_len,
			size_t len)
{
	struct spi_transfer xfer = {
		.tx_buf = fp->tx,
		.rx_buf = fp->rx,
		.len = len,
		.bits_per_word = 8,
		.speed_hz = TRAN_FP_PROBE_HZ,
		.delay_usecs = 5,
	};

	memset(fp->tx, 0, sizeof(fp->tx));
	memset(fp->rx, 0, sizeof(fp->rx));
	memcpy(fp->tx, cmd, cmd_len);
	return spi_sync_transfer(fp->spi, &xfer, 1);
}

static u16 tran_fp_rx_id(const struct tran_fp *fp)
{
	return fp->rx[6] << 8 | fp->rx[7];
}

/*
 * Two chip families answer in different ways. The first replies right after
 * a wake-up command, the second only once its bridge has been configured.
 */
static int tran_fp_read_id(struct tran_fp *fp, u16 *id)
{
	static const u8 wake[] = { 0x09, 0xf6, 0xc6, 0x01 };
	static const u8 read_a[] = { 0x04, 0xfb, 0x9a, 0x8b, 0x00, 0x00, 0x10 };
	static const u8 unlock[] = { 0x06, 0xf9 };
	static const u8 setup[] = { 0x05, 0xfa, 0x85, 0xc0, 0x00, 0x01,
				    0x11, 0xee, 0x02 };
	static const u8 start[] = { 0x09, 0xf6, 0xa4, 0x01 };
	static const u8 read_b[] = { 0x04, 0xfb, 0x85, 0xc0 };
	int ret;

	ret = tran_fp_xfer(fp, wake, sizeof(wake), 4);
	if (ret)
		return ret;
	ret = tran_fp_xfer(fp, read_a, sizeof(read_a), 8);
	if (ret)
		return ret;

	*id = tran_fp_rx_id(fp);
	if (*id == 0x9362 || *id == 0x9371 || *id == 0x9391)
		return 0;

	ret = tran_fp_xfer(fp, unlock, sizeof(unlock), 4);
	if (ret)
		return ret;
	ret = tran_fp_xfer(fp, setup, sizeof(setup), 12);
	if (ret)
		return ret;
	ret = tran_fp_xfer(fp, start, sizeof(start), 4);
	if (ret)
		return ret;
	ret = tran_fp_xfer(fp, read_b, sizeof(read_b), 8);
	if (ret)
		return ret;

	*id = tran_fp_rx_id(fp);
	return *id == 0x95a8 ? 0 : -ENODEV;
}

static int tran_fp_detect(struct tran_fp *fp)
{
	u16 id = 0;
	int ret;
	int i;

	ret = tran_fp_reset(fp);
	if (ret)
		return ret;
	usleep_range(2000, 2500);

	for (i = 0; i < TRAN_FP_ID_TRIES; i++) {
		ret = tran_fp_read_id(fp, &id);
		if (!ret) {
			dev_info(&fp->spi->dev, "FocalTech sensor, id %#06x\n",
				 id);
			return 0;
		}
	}
	dev_err(&fp->spi->dev, "no known sensor, id %#06x: %d\n", id, ret);
	return ret;
}

static void tran_fp_uevent(struct tran_fp *fp, char *event)
{
	char *envp[] = { event, NULL };

	kobject_uevent_env(&fp->misc.this_device->kobj, KOBJ_CHANGE, envp);
}

static void tran_fp_event_work(struct work_struct *work)
{
	struct tran_fp *fp = container_of(work, struct tran_fp, event_work);

	/* Keep the system up until the HAL has taken its own wakelock. */
	__pm_wakeup_event(fp->ws, TRAN_FP_EVENT_WAKE_MS);
	tran_fp_uevent(fp, "FF_INTERRUPT");
}

static irqreturn_t tran_fp_irq(int irq, void *data)
{
	struct tran_fp *fp = data;

	if (READ_ONCE(fp->config.enable_fasync) && fp->fasync)
		kill_fasync(&fp->fasync, SIGIO, POLL_IN);
	else
		schedule_work(&fp->event_work);
	return IRQ_HANDLED;
}

static int tran_fp_fb_event(struct notifier_block *nb, unsigned long event,
			    void *data)
{
	struct tran_fp *fp = container_of(nb, struct tran_fp, fb_nb);
	struct fb_event *evdata = data;

	if (event != FB_EVENT_BLANK)
		return NOTIFY_DONE;

	switch (*(int *)evdata->data) {
	case FB_BLANK_UNBLANK:
		tran_fp_uevent(fp, "FF_SCREEN_ON");
		break;
	case FB_BLANK_POWERDOWN:
		tran_fp_uevent(fp, "FF_SCREEN_OFF");
		break;
	}
	return NOTIFY_OK;
}

static int tran_fp_fb_register(struct tran_fp *fp)
{
	int ret;

	if (fp->fb_registered)
		return 0;

	ret = fb_register_client(&fp->fb_nb);
	if (!ret)
		fp->fb_registered = true;
	return ret;
}

static int tran_fp_init_driver(struct tran_fp *fp)
{
	int irq = fp->spi->irq;
	int ret;

	if (fp->irq_requested)
		return 0;

	if (fp->config.enable_spidev) {
		dev_err(&fp->spi->dev, "raw spidev access is not supported\n");
		return -EOPNOTSUPP;
	}

	ret = tran_fp_fb_register(fp);
	if (ret)
		return ret;

	ret = request_irq(irq, tran_fp_irq, IRQF_TRIGGER_RISING, "ff_irq", fp);
	if (ret)
		return ret;

	ret = enable_irq_wake(irq);
	if (ret) {
		free_irq(irq, fp);
		return ret;
	}
	fp->irq_requested = true;
	fp->irq_on = true;

	tran_fp_clk(fp, true);
	return 0;
}

static void tran_fp_free_driver(struct tran_fp *fp)
{
	if (!fp->irq_requested)
		return;

	disable_irq_wake(fp->spi->irq);
	free_irq(fp->spi->irq, fp);
	fp->irq_requested = false;
	fp->irq_on = false;
	cancel_work_sync(&fp->event_work);

	fb_unregister_client(&fp->fb_nb);
	fp->fb_registered = false;
	tran_fp_clk(fp, false);
}

static int tran_fp_report_key(struct tran_fp *fp, const void __user *arg)
{
	struct ff_key_event key;

	if (copy_from_user(&key, arg, sizeof(key)))
		return -EFAULT;

	input_report_key(fp->input, key.code, key.value);
	input_sync(fp->input);
	return 0;
}

static int tran_fp_sync_config(struct tran_fp *fp, const void __user *arg)
{
	struct ff_config config;

	if (copy_from_user(&config, arg, sizeof(config)))
		return -EFAULT;

	fp->config = config;
	return 0;
}

static int tran_fp_get_version(void __user *arg)
{
	static const char version[FF_VERSION_LEN] = FF_VERSION;

	return copy_to_user(arg, version, sizeof(version)) ? -EFAULT : 0;
}

static struct tran_fp *tran_fp_from_file(struct file *filp)
{
	return container_of(filp->private_data, struct tran_fp, misc);
}

static long tran_fp_ioctl(struct file *filp, unsigned int cmd,
			  unsigned long arg)
{
	struct tran_fp *fp = tran_fp_from_file(filp);
	void __user *uarg = (void __user *)arg;
	int ret = 0;

	mutex_lock(&fp->lock);
	switch (cmd) {
	case FF_IOC_INIT_DRIVER:
		ret = tran_fp_init_driver(fp);
		break;
	case FF_IOC_FREE_DRIVER:
		tran_fp_free_driver(fp);
		break;
	case FF_IOC_RESET_DEVICE:
		ret = tran_fp_reset(fp);
		break;
	case FF_IOC_ENABLE_IRQ:
		tran_fp_irq_set(fp, true);
		break;
	case FF_IOC_DISABLE_IRQ:
		tran_fp_irq_set(fp, false);
		break;
	case FF_IOC_ENABLE_SPI_CLK:
		tran_fp_clk(fp, true);
		break;
	case FF_IOC_DISABLE_SPI_CLK:
		tran_fp_clk(fp, false);
		break;
	case FF_IOC_ENABLE_POWER:
		ret = tran_fp_power(fp, true);
		break;
	case FF_IOC_DISABLE_POWER:
		ret = tran_fp_power(fp, false);
		break;
	case FF_IOC_REPORT_KEY_EVENT:
		ret = tran_fp_report_key(fp, uarg);
		break;
	case FF_IOC_SYNC_CONFIG:
		ret = tran_fp_sync_config(fp, uarg);
		break;
	case FF_IOC_GET_VERSION:
		ret = tran_fp_get_version(uarg);
		break;
	default:
		/*
		 * The HAL also sends newer commands, such as setting vendor
		 * information. The stock driver ignores them and returns 0,
		 * and the HAL treats anything else as a device failure.
		 */
		dev_warn_once(&fp->spi->dev, "ignored command %#x\n", cmd);
		break;
	}
	mutex_unlock(&fp->lock);
	return ret;
}

#ifdef CONFIG_COMPAT
static long tran_fp_compat_ioctl(struct file *filp, unsigned int cmd,
				 unsigned long arg)
{
	return tran_fp_ioctl(filp, cmd, (unsigned long)compat_ptr(arg));
}
#endif

static int tran_fp_open(struct inode *inode, struct file *filp)
{
	return nonseekable_open(inode, filp);
}

static int tran_fp_fasync(int fd, struct file *filp, int on)
{
	return fasync_helper(fd, filp, on, &tran_fp_from_file(filp)->fasync);
}

static int tran_fp_release(struct inode *inode, struct file *filp)
{
	return tran_fp_fasync(-1, filp, 0);
}

static const struct file_operations tran_fp_fops = {
	.owner		= THIS_MODULE,
	.open		= tran_fp_open,
	.release	= tran_fp_release,
	.unlocked_ioctl	= tran_fp_ioctl,
#ifdef CONFIG_COMPAT
	.compat_ioctl	= tran_fp_compat_ioctl,
#endif
	.fasync		= tran_fp_fasync,
	.llseek		= no_llseek,
};

/* The biometrics service picks its vendor library from this string. */
static ssize_t vendor_name_show(struct kobject *kobj,
				struct kobj_attribute *attr, char *buf)
{
	return sprintf(buf, "focaltech_tee\n");
}

static struct kobj_attribute vendor_name_attr = __ATTR_RO(vendor_name);

static int tran_fp_input_init(struct tran_fp *fp)
{
	static const unsigned int keys[] = {
		KEY_ENTER, KEY_HOME, KEY_UP, KEY_LEFT, KEY_RIGHT, KEY_DOWN,
		KEY_POWER, KEY_MENU, KEY_WAKEUP, KEY_BACK, TRAN_FP_KEY_VENDOR,
		KEY_CAMERA,
	};
	int i;

	fp->input = devm_input_allocate_device(&fp->spi->dev);
	if (!fp->input)
		return -ENOMEM;

	fp->input->name = "tran-keys";
	for (i = 0; i < ARRAY_SIZE(keys); i++)
		input_set_capability(fp->input, EV_KEY, keys[i]);
	return input_register_device(fp->input);
}

static int tran_fp_pinctrl_init(struct tran_fp *fp)
{
	struct device *dev = &fp->spi->dev;

	fp->pinctrl = devm_pinctrl_get(dev);
	if (IS_ERR(fp->pinctrl))
		return PTR_ERR(fp->pinctrl);

	fp->reset_high = pinctrl_lookup_state(fp->pinctrl,
					      "tran_fp_reset_high");
	if (IS_ERR(fp->reset_high))
		return PTR_ERR(fp->reset_high);

	fp->reset_low = pinctrl_lookup_state(fp->pinctrl, "tran_fp_reset_low");
	if (IS_ERR(fp->reset_low))
		return PTR_ERR(fp->reset_low);

	fp->irq_active = pinctrl_lookup_state(fp->pinctrl, "tran_fp_pin_irq");
	return PTR_ERR_OR_ZERO(fp->irq_active);
}

static int tran_fp_probe(struct spi_device *spi)
{
	struct device *dev = &spi->dev;
	struct tran_fp *fp;
	int ret;

	if (spi->irq <= 0)
		return spi->irq ? spi->irq : -EINVAL;

	fp = devm_kzalloc(dev, sizeof(*fp), GFP_KERNEL);
	if (!fp)
		return -ENOMEM;

	fp->spi = spi;
	mutex_init(&fp->lock);
	INIT_WORK(&fp->event_work, tran_fp_event_work);
	fp->fb_nb.notifier_call = tran_fp_fb_event;

	spi->mode = SPI_MODE_0;
	spi->bits_per_word = 8;
	spi->max_speed_hz = TRAN_FP_MAX_HZ;
	ret = spi_setup(spi);
	if (ret)
		return ret;

	ret = tran_fp_pinctrl_init(fp);
	if (ret) {
		dev_err(dev, "pinctrl states missing: %d\n", ret);
		return ret;
	}

	fp->vdd = devm_regulator_get(dev, "vmch");
	if (IS_ERR(fp->vdd))
		return PTR_ERR(fp->vdd);
	ret = regulator_set_voltage(fp->vdd, TRAN_FP_SUPPLY_UV,
				    TRAN_FP_SUPPLY_UV);
	if (ret) {
		dev_err(dev, "cannot set the supply voltage: %d\n", ret);
		return ret;
	}
	ret = tran_fp_power(fp, true);
	if (ret)
		return ret;

	ret = tran_fp_detect(fp);
	if (ret)
		goto err_power;

	ret = pinctrl_select_state(fp->pinctrl, fp->irq_active);
	if (ret)
		goto err_power;

	ret = tran_fp_input_init(fp);
	if (ret)
		goto err_power;

	fp->ws = wakeup_source_register(NULL, "tran_wakelock");
	if (!fp->ws) {
		ret = -ENOMEM;
		goto err_power;
	}

	fp->kobj = kobject_create_and_add("tran_fp", kernel_kobj);
	if (!fp->kobj) {
		ret = -ENOMEM;
		goto err_ws;
	}
	ret = sysfs_create_file(fp->kobj, &vendor_name_attr.attr);
	if (ret)
		goto err_kobj;

	spi_set_drvdata(spi, fp);
	fp->misc.minor = MISC_DYNAMIC_MINOR;
	fp->misc.name = "focaltech_fp";
	fp->misc.fops = &tran_fp_fops;

	/* Hold off the HAL until the notifier is in place. */
	mutex_lock(&fp->lock);
	ret = misc_register(&fp->misc);
	if (!ret) {
		ret = tran_fp_fb_register(fp);
		if (ret)
			misc_deregister(&fp->misc);
	}
	mutex_unlock(&fp->lock);
	if (ret)
		goto err_kobj;
	return 0;

err_kobj:
	kobject_put(fp->kobj);
err_ws:
	wakeup_source_unregister(fp->ws);
err_power:
	tran_fp_power(fp, false);
	return ret;
}

static const struct of_device_id tran_fp_of_match[] = {
	{ .compatible = "tran_fp" },
	{ }
};
MODULE_DEVICE_TABLE(of, tran_fp_of_match);

static struct spi_driver tran_fp_driver = {
	.driver = {
		.name		= "tran_fp",
		.of_match_table	= tran_fp_of_match,
		/* The HAL may hold the device open for as long as we run. */
		.suppress_bind_attrs = true,
	},
	.probe = tran_fp_probe,
};
builtin_driver(tran_fp_driver, spi_register_driver);

MODULE_DESCRIPTION("FocalTech FT93xx fingerprint control driver for Infinix X666");
MODULE_LICENSE("GPL v2");
