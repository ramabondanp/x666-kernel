// SPDX-License-Identifier: GPL-2.0
/*
 * Awinic AW8601W voice coil motor driver
 */

#include <linux/delay.h>
#include <linux/fs.h>
#include <linux/i2c.h>
#include <linux/kernel.h>
#include <linux/uaccess.h>

#include "lens_info.h"

#define AW8601W_I2C_ADDR	0x0c
#define AW8601W_REG_POSITION	0x03
#define AW8601W_MAX_POSITION	1023
#define AW8601W_TRIES		6
#define AW8601W_DELAY		0xfe

static struct i2c_client *aw8601w_client;
static spinlock_t *aw8601w_lock;
static int *aw8601w_opened;

static unsigned long aw8601w_inf;
static unsigned long aw8601w_macro = AW8601W_MAX_POSITION;
static unsigned long aw8601w_position;

/* Register and value, or a pause of 100 us */
static const u8 aw8601w_init_table[][2] = {
	{ 0x02, 0x01 },
	{ 0x02, 0x00 },
	{ AW8601W_DELAY, },
	{ 0x02, 0x02 },
	{ 0x06, 0x40 },
	{ 0x07, 0x60 },
	{ AW8601W_DELAY, },
};

static int aw8601w_send_table(void)
{
	int i, ret;
	u8 buf[2];

	for (i = 0; i < ARRAY_SIZE(aw8601w_init_table); i++) {
		if (aw8601w_init_table[i][0] == AW8601W_DELAY) {
			usleep_range(100, 200);
			continue;
		}

		buf[0] = aw8601w_init_table[i][0];
		buf[1] = aw8601w_init_table[i][1];
		ret = i2c_master_send(aw8601w_client, buf, sizeof(buf));
		if (ret < 0)
			return ret;
	}

	return 0;
}

static unsigned long aw8601w_read_position(void)
{
	u8 reg = AW8601W_REG_POSITION;
	u8 data[2] = { 0 };
	struct i2c_msg msg[2] = {
		{
			.addr = aw8601w_client->addr,
			.len = sizeof(reg),
			.buf = &reg,
		}, {
			.addr = aw8601w_client->addr,
			.flags = I2C_M_RD,
			.len = sizeof(data),
			.buf = data,
		},
	};

	if (i2c_transfer(aw8601w_client->adapter, msg, 2) != 2)
		return 0;

	return data[0] << 8 | data[1];
}

static void aw8601w_start(void)
{
	unsigned long position;
	int i, ret = 0;

	for (i = 0; i < AW8601W_TRIES; i++) {
		ret = aw8601w_send_table();
		if (!ret)
			break;
	}
	if (ret)
		pr_err("AW8601W: init failed: %d\n", ret);

	position = aw8601w_read_position();

	spin_lock(aw8601w_lock);
	aw8601w_position = position;
	*aw8601w_opened = 2;
	spin_unlock(aw8601w_lock);
}

static int aw8601w_move(unsigned long position)
{
	u8 buf[3] = { AW8601W_REG_POSITION, position >> 8, position };
	int i, ret;

	if (position < aw8601w_inf || position > aw8601w_macro)
		return -EINVAL;

	aw8601w_client->addr = AW8601W_I2C_ADDR;

	if (*aw8601w_opened == 1)
		aw8601w_start();

	if (position == aw8601w_position)
		return 0;

	for (i = 0; i < AW8601W_TRIES; i++) {
		ret = i2c_master_send(aw8601w_client, buf, sizeof(buf));
		if (ret >= 0)
			break;
	}
	if (ret < 0) {
		pr_err_ratelimited("AW8601W: move failed: %d\n", ret);
		return ret;
	}

	spin_lock(aw8601w_lock);
	aw8601w_position = position;
	spin_unlock(aw8601w_lock);

	return 0;
}

static int aw8601w_get_info(struct stAF_MotorInfo __user *arg)
{
	struct stAF_MotorInfo info;

	memset(&info, 0, sizeof(info));
	info.u4CurrentPosition = aw8601w_position;
	info.u4MacroPosition = aw8601w_macro;
	info.u4InfPosition = aw8601w_inf;
	info.bIsMotorMoving = 1;
	info.bIsMotorOpen = *aw8601w_opened > 0;
	info.bIsSupportSR = 1;

	return copy_to_user(arg, &info, sizeof(info)) ? -EFAULT : 0;
}

static int aw8601w_set_limit(unsigned long *limit, unsigned long position)
{
	if (position > AW8601W_MAX_POSITION)
		return -EINVAL;

	spin_lock(aw8601w_lock);
	*limit = position;
	spin_unlock(aw8601w_lock);

	return 0;
}

long AW8601WAF_Ioctl(struct file *a_pstFile, unsigned int a_u4Command,
		     unsigned long a_u4Param)
{
	switch (a_u4Command) {
	case AFIOC_G_MOTORINFO:
		return aw8601w_get_info((void __user *)a_u4Param);
	case AFIOC_T_MOVETO:
		return aw8601w_move(a_u4Param);
	case AFIOC_T_SETINFPOS:
		return aw8601w_set_limit(&aw8601w_inf, a_u4Param);
	case AFIOC_T_SETMACROPOS:
		return aw8601w_set_limit(&aw8601w_macro, a_u4Param);
	default:
		return -EPERM;
	}
}

int AW8601WAF_Release(struct inode *a_pstInode, struct file *a_pstFile)
{
	spin_lock(aw8601w_lock);
	*aw8601w_opened = 0;
	spin_unlock(aw8601w_lock);

	return 0;
}

int AW8601WAF_SetI2Cclient(struct i2c_client *pstAF_I2Cclient,
			   spinlock_t *pAF_SpinLock, int *pAF_Opened)
{
	aw8601w_client = pstAF_I2Cclient;
	aw8601w_lock = pAF_SpinLock;
	aw8601w_opened = pAF_Opened;

	return 1;
}

int AW8601WAF_GetFileName(unsigned char *pFileName)
{
	pFileName[0] = '\0';

	return 1;
}
