// SPDX-License-Identifier: GPL-2.0-only
/*
 * Flashlight driver for the Awinic AW36514 and Orient-Chip OCP81373.
 *
 * Both chips use the same registers but need different brightness codes.
 * Register values follow the stock kernel of the Infinix HOT 20 5G (X666).
 */

#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/delay.h>
#include <linux/hrtimer.h>
#include <linux/i2c.h>
#include <linux/kernel.h>
#include <linux/ktime.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/pinctrl/consumer.h>
#include <linux/platform_device.h>
#include <linux/workqueue.h>

#include "flashlight-core.h"

#define AW36514_NAME			"aw36514"

#define AW36514_REG_ENABLE		0x01
#define AW36514_REG_FLASH_LEVEL_CH1	0x03
#define AW36514_REG_FLASH_LEVEL_CH2	0x04
#define AW36514_REG_TORCH_LEVEL_CH1	0x05
#define AW36514_REG_TORCH_LEVEL_CH2	0x06
#define AW36514_REG_BOOST_CONFIG	0x07
#define AW36514_REG_TIMING_CONFIG	0x08
#define AW36514_REG_DEVICE_ID		0x0c

#define AW36514_ENABLE_CH1		BIT(0)
#define AW36514_ENABLE_CH2		BIT(1)
#define AW36514_MODE_TORCH		0x08
#define AW36514_MODE_FLASH		0x0c
#define AW36514_MODE_MASK		0x0c
#define AW36514_SOFT_RESET		0x80
#define AW36514_BOOST_INIT		0x80
#define AW36514_TIMING_INIT		0x1f

#define AW36514_ID			0x0a
#define OCP81373_ID			0x3a

#define AW36514_CHANNEL_CH1		0
#define AW36514_CHANNEL_CH2		1
#define AW36514_CHANNEL_NUM		2

#define AW36514_LEVEL_NUM		32
#define AW36514_LEVEL_TORCH		7
#define AW36514_MAX_TORCH_DUTY		(AW36514_LEVEL_TORCH - 1)

#define AW36514_I2C_RETRIES		5
#define AW36514_I2C_RETRY_MS		2
#define AW36514_DEFAULT_TIMEOUT_MS	100

struct aw36514_levels {
	u8 id;
	u8 torch[AW36514_LEVEL_NUM];
	u8 flash[AW36514_LEVEL_NUM];
};

static const struct aw36514_levels aw36514_levels[] = {
	{
		.id = AW36514_ID,
		.torch = { 25, 60, 78, 122, 153, 184, 215 },
		.flash = {
			2, 6, 10, 17, 20, 23, 26, 63,
			67, 71, 75, 79, 83, 87, 91, 95,
			99, 103, 107, 111, 115, 119, 123, 127,
			131, 135, 139, 143, 147, 151, 155, 159
		},
	}, {
		.id = OCP81373_ID,
		.torch = { 12, 30, 39, 62, 78, 94, 110 },
		.flash = {
			128, 134, 138, 142, 146, 150, 154, 30,
			32, 34, 36, 38, 40, 42, 44, 46,
			48, 50, 52, 54, 56, 58, 60, 62,
			64, 66, 68, 70, 72, 74, 76, 78
		},
	},
};

/* mA for each level, reported to userspace */
static const int aw36514_current[AW36514_LEVEL_NUM] = {
	39, 91, 120, 185, 232, 279, 325, 373,
	396, 419, 443, 467, 490, 514, 537, 560,
	584, 607, 631, 655, 678, 701, 725, 748,
	772, 795, 819, 842, 865, 889, 912, 936
};

/* protects use_count */
static DEFINE_MUTEX(aw36514_mutex);
/* protects aw36514_reg_enable and the matching register */
static DEFINE_MUTEX(aw36514_enable_lock);

static struct i2c_client *aw36514_i2c_client;
static struct pinctrl *aw36514_pinctrl;
static struct pinctrl_state *aw36514_hwen_high;
static struct pinctrl_state *aw36514_hwen_low;

static struct work_struct aw36514_work_ch1;
static struct work_struct aw36514_work_ch2;
static struct hrtimer aw36514_timer_ch1;
static struct hrtimer aw36514_timer_ch2;
static unsigned int aw36514_timeout_ms[AW36514_CHANNEL_NUM];

static int use_count;
static int aw36514_level_ch1 = -1;
static int aw36514_level_ch2 = -1;
static u8 aw36514_reg_enable;

static int aw36514_i2c_read(struct i2c_client *client, u8 reg)
{
	int i, ret = -EIO;

	for (i = 0; i < AW36514_I2C_RETRIES; i++) {
		ret = i2c_smbus_read_byte_data(client, reg);
		if (ret >= 0)
			return ret;
		msleep(AW36514_I2C_RETRY_MS);
	}

	pr_err("failed to read 0x%02x: %d\n", reg, ret);
	return ret;
}

static int aw36514_i2c_write(struct i2c_client *client, u8 reg, u8 val)
{
	int i, ret = -EIO;

	for (i = 0; i < AW36514_I2C_RETRIES; i++) {
		ret = i2c_smbus_write_byte_data(client, reg, val);
		if (ret >= 0)
			return ret;
		msleep(AW36514_I2C_RETRY_MS);
	}

	pr_err("failed to write 0x%02x: %d\n", reg, ret);
	return ret;
}

static void aw36514_pinctrl_set(struct pinctrl_state *state)
{
	int ret = pinctrl_select_state(aw36514_pinctrl, state);

	if (ret)
		pr_err("failed to set the enable pin: %d\n", ret);
}

static const struct aw36514_levels *aw36514_get_levels(void)
{
	int i, id = aw36514_i2c_read(aw36514_i2c_client, AW36514_REG_DEVICE_ID);

	if (id < 0)
		return ERR_PTR(id);

	for (i = 0; i < ARRAY_SIZE(aw36514_levels); i++)
		if (aw36514_levels[i].id == id)
			return &aw36514_levels[i];

	pr_err("unknown chip ID 0x%02x\n", id);
	return ERR_PTR(-ENODEV);
}

static int aw36514_set_level(int channel, int level)
{
	const struct aw36514_levels *levels;
	u8 torch_reg, flash_reg;
	int ret, flash_ret;

	/* The brightness codes of one chip are unsafe on the other. */
	levels = aw36514_get_levels();
	if (IS_ERR(levels))
		return PTR_ERR(levels);

	level = clamp(level, 0, AW36514_LEVEL_NUM - 1);
	if (channel == AW36514_CHANNEL_CH1) {
		torch_reg = AW36514_REG_TORCH_LEVEL_CH1;
		flash_reg = AW36514_REG_FLASH_LEVEL_CH1;
		aw36514_level_ch1 = level;
	} else {
		torch_reg = AW36514_REG_TORCH_LEVEL_CH2;
		flash_reg = AW36514_REG_FLASH_LEVEL_CH2;
		aw36514_level_ch2 = level;
	}

	ret = aw36514_i2c_write(aw36514_i2c_client, torch_reg,
				levels->torch[level]);
	flash_ret = aw36514_i2c_write(aw36514_i2c_client, flash_reg,
				      levels->flash[level]);

	return ret < 0 ? ret : flash_ret;
}

static int aw36514_enable(int channel)
{
	int level, ret;
	u8 bits;

	if (channel == AW36514_CHANNEL_CH1) {
		bits = AW36514_ENABLE_CH1;
		level = aw36514_level_ch1;
	} else {
		bits = AW36514_ENABLE_CH2;
		level = aw36514_level_ch2;
	}
	bits |= level < AW36514_LEVEL_TORCH ? AW36514_MODE_TORCH :
					      AW36514_MODE_FLASH;

	mutex_lock(&aw36514_enable_lock);
	aw36514_reg_enable |= bits;
	ret = aw36514_i2c_write(aw36514_i2c_client, AW36514_REG_ENABLE,
				aw36514_reg_enable);
	mutex_unlock(&aw36514_enable_lock);

	return ret;
}

static int aw36514_disable(int channel)
{
	u8 self, other;
	int ret;

	if (channel == AW36514_CHANNEL_CH1) {
		self = AW36514_ENABLE_CH1;
		other = AW36514_ENABLE_CH2;
	} else {
		self = AW36514_ENABLE_CH2;
		other = AW36514_ENABLE_CH1;
	}

	mutex_lock(&aw36514_enable_lock);
	/* Both channels share the mode bits, so the last user clears them. */
	if (!(aw36514_reg_enable & other))
		aw36514_reg_enable &= ~AW36514_MODE_MASK;
	aw36514_reg_enable &= ~self;
	ret = aw36514_i2c_write(aw36514_i2c_client, AW36514_REG_ENABLE,
				aw36514_reg_enable);
	mutex_unlock(&aw36514_enable_lock);

	return ret;
}

static int aw36514_init(void)
{
	int ret;

	usleep_range(2000, 2500);

	mutex_lock(&aw36514_enable_lock);
	aw36514_i2c_write(aw36514_i2c_client, AW36514_REG_ENABLE, 0);
	aw36514_reg_enable = 0;
	mutex_unlock(&aw36514_enable_lock);

	ret = aw36514_i2c_write(aw36514_i2c_client, AW36514_REG_TIMING_CONFIG,
				AW36514_TIMING_INIT);
	/* Stock raises the enable pin after these writes. */
	aw36514_pinctrl_set(aw36514_hwen_high);

	return ret;
}

static void aw36514_uninit(void)
{
	aw36514_disable(AW36514_CHANNEL_CH1);
	aw36514_disable(AW36514_CHANNEL_CH2);
	aw36514_pinctrl_set(aw36514_hwen_low);
}

static void aw36514_work_disable_ch1(struct work_struct *data)
{
	aw36514_disable(AW36514_CHANNEL_CH1);
}

static void aw36514_work_disable_ch2(struct work_struct *data)
{
	aw36514_disable(AW36514_CHANNEL_CH2);
}

static enum hrtimer_restart aw36514_timer_func_ch1(struct hrtimer *timer)
{
	schedule_work(&aw36514_work_ch1);
	return HRTIMER_NORESTART;
}

static enum hrtimer_restart aw36514_timer_func_ch2(struct hrtimer *timer)
{
	schedule_work(&aw36514_work_ch2);
	return HRTIMER_NORESTART;
}

static int aw36514_operate(int channel, int enable)
{
	struct hrtimer *timer = channel == AW36514_CHANNEL_CH1 ?
				&aw36514_timer_ch1 : &aw36514_timer_ch2;
	int ret;

	if (enable != 1) {
		ret = aw36514_disable(channel);
		hrtimer_cancel(timer);
		return ret;
	}

	if (aw36514_timeout_ms[channel])
		hrtimer_start(timer, ms_to_ktime(aw36514_timeout_ms[channel]),
			      HRTIMER_MODE_REL);

	return aw36514_enable(channel);
}

static int aw36514_ioctl(unsigned int cmd, unsigned long arg)
{
	struct flashlight_dev_arg *fl_arg = (struct flashlight_dev_arg *)arg;
	int channel = fl_arg->channel;

	if (channel < 0 || channel >= AW36514_CHANNEL_NUM) {
		pr_err("invalid channel %d\n", channel);
		return -EINVAL;
	}

	switch (cmd) {
	case FLASH_IOC_SET_TIME_OUT_TIME_MS:
		aw36514_timeout_ms[channel] = fl_arg->arg;
		return 0;
	case FLASH_IOC_SET_DUTY:
		aw36514_set_level(channel, fl_arg->arg);
		return 0;
	case FLASH_IOC_SET_ONOFF:
		aw36514_operate(channel, fl_arg->arg);
		return 0;
	case FLASH_IOC_GET_DUTY_NUMBER:
		fl_arg->arg = AW36514_LEVEL_NUM;
		return 0;
	case FLASH_IOC_GET_MAX_TORCH_DUTY:
		fl_arg->arg = AW36514_MAX_TORCH_DUTY;
		return 0;
	case FLASH_IOC_GET_DUTY_CURRENT:
		fl_arg->arg = aw36514_current[clamp(fl_arg->arg, 0,
						    AW36514_LEVEL_NUM - 1)];
		return 0;
	default:
		return -ENOTTY;
	}
}

static int aw36514_open(void)
{
	return 0;
}

static int aw36514_release(void)
{
	mutex_lock(&aw36514_mutex);
	if (use_count > 0 && !--use_count)
		aw36514_uninit();
	mutex_unlock(&aw36514_mutex);

	return 0;
}

static int aw36514_set_driver(int set)
{
	/* The flashlight core always drops its reference in release(). */
	if (!set)
		return 0;

	mutex_lock(&aw36514_mutex);
	if (!use_count)
		aw36514_init();
	use_count++;
	mutex_unlock(&aw36514_mutex);

	return 0;
}

static ssize_t aw36514_strobe_store(struct flashlight_arg arg)
{
	if (arg.channel < 0 || arg.channel >= AW36514_CHANNEL_NUM)
		return -EINVAL;

	aw36514_set_driver(1);
	aw36514_set_level(arg.channel, arg.level);
	aw36514_enable(arg.channel);
	msleep(arg.dur);
	aw36514_disable(arg.channel);
	aw36514_release();

	return 0;
}

static struct flashlight_operations aw36514_ops = {
	.flashlight_open = aw36514_open,
	.flashlight_release = aw36514_release,
	.flashlight_ioctl = aw36514_ioctl,
	.flashlight_strobe_store = aw36514_strobe_store,
	.flashlight_set_driver = aw36514_set_driver,
};

static int aw36514_i2c_probe(struct i2c_client *client,
			     const struct i2c_device_id *id)
{
	int val;

	if (!i2c_check_functionality(client->adapter, I2C_FUNC_I2C))
		return -ENODEV;

	aw36514_i2c_client = client;

	val = aw36514_i2c_read(client, AW36514_REG_BOOST_CONFIG);
	if (val >= 0) {
		aw36514_i2c_write(client, AW36514_REG_BOOST_CONFIG,
				  val | AW36514_BOOST_INIT);
		msleep(5);
	}

	INIT_WORK(&aw36514_work_ch1, aw36514_work_disable_ch1);
	INIT_WORK(&aw36514_work_ch2, aw36514_work_disable_ch2);
	hrtimer_init(&aw36514_timer_ch1, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
	aw36514_timer_ch1.function = aw36514_timer_func_ch1;
	hrtimer_init(&aw36514_timer_ch2, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
	aw36514_timer_ch2.function = aw36514_timer_func_ch2;
	aw36514_timeout_ms[AW36514_CHANNEL_CH1] = AW36514_DEFAULT_TIMEOUT_MS;
	aw36514_timeout_ms[AW36514_CHANNEL_CH2] = AW36514_DEFAULT_TIMEOUT_MS;
	use_count = 0;

	if (flashlight_dev_register(AW36514_NAME, &aw36514_ops)) {
		dev_err(&client->dev, "failed to register the flashlight\n");
		return -EFAULT;
	}

	return 0;
}

static int aw36514_i2c_remove(struct i2c_client *client)
{
	flashlight_dev_unregister(AW36514_NAME);

	hrtimer_cancel(&aw36514_timer_ch1);
	hrtimer_cancel(&aw36514_timer_ch2);
	flush_work(&aw36514_work_ch1);
	flush_work(&aw36514_work_ch2);

	return 0;
}

static void aw36514_i2c_shutdown(struct i2c_client *client)
{
	aw36514_i2c_write(client, AW36514_REG_ENABLE, AW36514_SOFT_RESET);
}

static const struct i2c_device_id aw36514_i2c_id[] = {
	{ AW36514_NAME, 0 },
	{ }
};
MODULE_DEVICE_TABLE(i2c, aw36514_i2c_id);

static const struct of_device_id aw36514_i2c_of_match[] = {
	{ .compatible = "awinic,aw36514" },
	{ }
};
MODULE_DEVICE_TABLE(of, aw36514_i2c_of_match);

static struct i2c_driver aw36514_i2c_driver = {
	.driver = {
		.name = AW36514_NAME,
		.of_match_table = aw36514_i2c_of_match,
	},
	.probe = aw36514_i2c_probe,
	.remove = aw36514_i2c_remove,
	.shutdown = aw36514_i2c_shutdown,
	.id_table = aw36514_i2c_id,
};

/* The enable pin belongs to a separate platform node in the stock DT. */
static int aw36514_probe(struct platform_device *pdev)
{
	aw36514_pinctrl = devm_pinctrl_get(&pdev->dev);
	if (IS_ERR(aw36514_pinctrl)) {
		dev_err(&pdev->dev, "failed to get pinctrl\n");
		return PTR_ERR(aw36514_pinctrl);
	}

	aw36514_hwen_high = pinctrl_lookup_state(aw36514_pinctrl, "hwen_high");
	if (IS_ERR(aw36514_hwen_high)) {
		dev_err(&pdev->dev, "failed to get the hwen_high state\n");
		return PTR_ERR(aw36514_hwen_high);
	}

	aw36514_hwen_low = pinctrl_lookup_state(aw36514_pinctrl, "hwen_low");
	if (IS_ERR(aw36514_hwen_low)) {
		dev_err(&pdev->dev, "failed to get the hwen_low state\n");
		return PTR_ERR(aw36514_hwen_low);
	}

	return i2c_add_driver(&aw36514_i2c_driver);
}

static int aw36514_remove(struct platform_device *pdev)
{
	i2c_del_driver(&aw36514_i2c_driver);

	return 0;
}

static const struct of_device_id aw36514_of_match[] = {
	{ .compatible = "awinic,aw36514" },
	{ }
};
MODULE_DEVICE_TABLE(of, aw36514_of_match);

static struct platform_driver aw36514_platform_driver = {
	.probe = aw36514_probe,
	.remove = aw36514_remove,
	.driver = {
		.name = AW36514_NAME,
		.of_match_table = aw36514_of_match,
	},
};
module_platform_driver(aw36514_platform_driver);

MODULE_LICENSE("GPL v2");
MODULE_DESCRIPTION("AW36514 and OCP81373 flashlight driver");
