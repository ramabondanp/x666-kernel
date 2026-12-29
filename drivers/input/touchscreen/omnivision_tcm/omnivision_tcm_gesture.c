// SPDX-License-Identifier: GPL-2.0-only
/*
 * Screen-off gestures of the Omnivision TCM touchscreen on the X666
 *
 * Userspace selects gestures with three characters written to
 * /proc/gesture_function. The first two name a gesture, the last one is '1'
 * to enable or '2' to disable it:
 *
 *   <letter>0	letter, or '^' for the arrow
 *   <hex id>	double tap (cc) and the music gestures (aa, ab, ba, bb)
 *   .l		all letters together
 *
 * KEY_F13 is reported for a gesture that is enabled. Reading the file then
 * returns the gesture once. /proc/gesture_state lists what is enabled.
 */

#include <linux/bitmap.h>
#include <linux/kernel.h>
#include <linux/mutex.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/uaccess.h>
#include "omnivision_tcm_core.h"

#define GESTURE_PROC_FUNCTION "gesture_function"
#define GESTURE_PROC_STATE "gesture_state"

#define GESTURE_CMD_LEN 3

enum gesture_id {
	GESTURE_MUSIC_AA = 0xaa,
	GESTURE_MUSIC_AB = 0xab,
	GESTURE_MUSIC_BA = 0xba,
	GESTURE_MUSIC_BB = 0xbb,
	GESTURE_DOUBLE = 0xcc,
};

static DEFINE_MUTEX(gesture_mutex);
static DECLARE_BITMAP(gesture_enabled, 256);
static bool gesture_letters_enabled;
static bool gesture_double_enabled;
static bool gesture_music_enabled;
static u8 gesture_last;

static struct proc_dir_entry *gesture_function_entry;
static struct proc_dir_entry *gesture_state_entry;

/* call with gesture_mutex held */
static void gesture_update(struct ovt_tcm_hcd *tcm_hcd)
{
	bool en = gesture_letters_enabled || gesture_double_enabled ||
			gesture_music_enabled;

	tran_gesture_fun_enable = en;
	tcm_hcd->wakeup_gesture_enabled = en;
}

/* translate the id of the controller to the one userspace knows */
static int gesture_translate(unsigned int id)
{
	switch (id) {
	case 0x01:
		return GESTURE_DOUBLE;
	case 0x05:
		return 'v';
	case 0x10:
		return 'o';
	case 0x41:
		return GESTURE_MUSIC_AA;
	case 0x42:
		return GESTURE_MUSIC_BB;
	case 0x44:
		return GESTURE_MUSIC_AB;
	case 0x48:
		return GESTURE_MUSIC_BA;
	case 'c':
	case 'e':
	case 'm':
	case 's':
	case 'w':
	case 'z':
		return id;
	default:
		return -EINVAL;
	}
}

int ovt_tcm_gesture_report(struct input_dev *input_dev, unsigned int id)
{
	int gesture = gesture_translate(id);
	bool en;

	if (gesture < 0)
		return gesture;

	mutex_lock(&gesture_mutex);
	en = test_bit(gesture, gesture_enabled);
	if (gesture >= 'a' && gesture <= 'z' && !gesture_letters_enabled)
		en = false;
	if (en)
		gesture_last = gesture;
	mutex_unlock(&gesture_mutex);

	if (!en)
		return -EPERM;

	input_report_key(input_dev, KEY_F13, 1);
	input_sync(input_dev);
	input_report_key(input_dev, KEY_F13, 0);
	input_sync(input_dev);

	return 0;
}

static ssize_t gesture_function_read(struct file *file, char __user *buf,
		size_t count, loff_t *ppos)
{
	char tmp[2] = { 0, '\n' };

	if (*ppos)
		return 0;

	mutex_lock(&gesture_mutex);
	tmp[0] = gesture_last == GESTURE_DOUBLE ? 'f' : gesture_last;
	gesture_last = 0;
	mutex_unlock(&gesture_mutex);

	return simple_read_from_buffer(buf, count, ppos, tmp, sizeof(tmp));
}

/* call with gesture_mutex held */
static int gesture_parse(const char *cmd)
{
	bool en = cmd[2] == '1';
	char hex[3] = { cmd[0], cmd[1] };
	u8 id;

	if (cmd[2] != '1' && cmd[2] != '2')
		return -EINVAL;

	if (cmd[1] == 'l') {
		gesture_letters_enabled = en;
		return 0;
	}

	if (cmd[1] == '0') {
		if (cmd[0] < 'A' || cmd[0] > 'z')
			return -EINVAL;
		id = cmd[0];
	} else {
		if (kstrtou8(hex, 16, &id))
			return -EINVAL;

		switch (id) {
		case GESTURE_MUSIC_AA:
		case GESTURE_MUSIC_AB:
		case GESTURE_MUSIC_BA:
		case GESTURE_MUSIC_BB:
			gesture_music_enabled = en;
			break;
		case GESTURE_DOUBLE:
			gesture_double_enabled = en;
			break;
		default:
			return -EINVAL;
		}
	}

	if (en)
		set_bit(id, gesture_enabled);
	else
		clear_bit(id, gesture_enabled);

	return 0;
}

static ssize_t gesture_function_write(struct file *file,
		const char __user *buf, size_t count, loff_t *ppos)
{
	struct ovt_tcm_hcd *tcm_hcd = PDE_DATA(file_inode(file));
	char cmd[GESTURE_CMD_LEN];
	int retval;

	if (count < sizeof(cmd))
		return -EINVAL;

	if (copy_from_user(cmd, buf, sizeof(cmd)))
		return -EFAULT;

	mutex_lock(&gesture_mutex);
	retval = gesture_parse(cmd);
	if (!retval)
		gesture_update(tcm_hcd);
	mutex_unlock(&gesture_mutex);

	return retval ? retval : count;
}

static const struct file_operations gesture_function_fops = {
	.owner = THIS_MODULE,
	.read = gesture_function_read,
	.write = gesture_function_write,
	.llseek = default_llseek,
};

static int gesture_state_show(struct seq_file *m, void *v)
{
	static const char ids[] = "womeczsv^>";
	int idx;

	mutex_lock(&gesture_mutex);
	for (idx = 0; ids[idx]; idx++)
		seq_printf(m, "%c:%d;\n", ids[idx],
				test_bit(ids[idx], gesture_enabled));
	seq_printf(m, "all:%d;\n", gesture_letters_enabled);
	seq_printf(m, "cc:%d;\n", test_bit(GESTURE_DOUBLE, gesture_enabled));
	mutex_unlock(&gesture_mutex);

	return 0;
}

void ovt_tcm_gesture_init(struct ovt_tcm_hcd *tcm_hcd)
{
	gesture_function_entry = proc_create_data(GESTURE_PROC_FUNCTION, 0666,
			NULL, &gesture_function_fops, tcm_hcd);
	if (!gesture_function_entry)
		LOGE(tcm_hcd->pdev->dev.parent,
				"Failed to create proc entry %s\n",
				GESTURE_PROC_FUNCTION);

	gesture_state_entry = proc_create_single(GESTURE_PROC_STATE, 0444,
			NULL, gesture_state_show);
	if (!gesture_state_entry)
		LOGE(tcm_hcd->pdev->dev.parent,
				"Failed to create proc entry %s\n",
				GESTURE_PROC_STATE);
}

void ovt_tcm_gesture_remove(void)
{
	proc_remove(gesture_state_entry);
	proc_remove(gesture_function_entry);
	tran_gesture_fun_enable = 0;
}
