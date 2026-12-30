// SPDX-License-Identifier: GPL-2.0
/*
 * GC6133 light sensor of the Infinix X666.
 *
 * The board registers this chip as the second rear camera, but it has no
 * MIPI output. Only the average brightness of the scene is read from it.
 */

#include <linux/kernel.h>
#include <linux/types.h>

#include "kd_camera_typedef.h"
#include "kd_imgsensor.h"
#include "kd_imgsensor_define.h"
#include "kd_imgsensor_errcode.h"
#include "imgsensor_i2c.h"
#include "imgsensor_sensor_list.h"

#define GC6133_I2C_ADDR		0x80
#define GC6133_I2C_SPEED	400

#define GC6133_REG_Y_AVERAGE	0x93
#define GC6133_REG_CHIP_ID	0xf0
#define GC6133_REG_PAGE		0xfe

static const u8 gc6133_init[][2] = {
	{0xfe, 0xa0}, {0xfe, 0xa0}, {0xfe, 0xa0}, {0xfa, 0x11}, {0xfc, 0x00},
	{0xf6, 0x00}, {0xfc, 0x12}, {0xfe, 0x00}, {0x01, 0x40}, {0x02, 0x12},
	{0x0d, 0x40}, {0x14, 0x7e}, {0x16, 0x05}, {0x17, 0x18}, {0x1c, 0x31},
	{0x1d, 0xb9}, {0x1f, 0x1a}, {0x73, 0x20}, {0x74, 0x71}, {0x77, 0x22},
	{0x7a, 0x08}, {0x11, 0x18}, {0x13, 0x48}, {0x12, 0xc8}, {0x70, 0xc8},
	{0x7b, 0x18}, {0x7d, 0x30}, {0x7e, 0x02}, {0xfe, 0x10}, {0xfe, 0x00},
	{0xfe, 0x00}, {0xfe, 0x00}, {0xfe, 0x00}, {0xfe, 0x00}, {0xfe, 0x10},
	{0xfe, 0x00}, {0x49, 0x61}, {0x4a, 0x40}, {0x4b, 0x58}, {0xfe, 0x00},
	{0x39, 0x02}, {0x3a, 0x80}, {0x20, 0x7e}, {0x26, 0x87}, {0x33, 0x10},
	{0x37, 0x06}, {0x2a, 0x21}, {0x3f, 0x16}, {0x52, 0xa6}, {0x53, 0x81},
	{0x54, 0x43}, {0x56, 0x78}, {0x57, 0xaa}, {0x58, 0xff}, {0x5b, 0x60},
	{0x5c, 0x50}, {0xab, 0x2a}, {0xac, 0xb5}, {0x5e, 0x06}, {0x5f, 0x06},
	{0x60, 0x44}, {0x61, 0xff}, {0x62, 0x69}, {0x63, 0x13}, {0x65, 0x13},
	{0x66, 0x26}, {0x67, 0x07}, {0x68, 0xf5}, {0x69, 0xea}, {0x6a, 0x21},
	{0x6b, 0x21}, {0x6c, 0xe4}, {0x6d, 0xfb}, {0x81, 0x3b}, {0x82, 0x3b},
	{0x83, 0x4b}, {0x84, 0x90}, {0x86, 0xf0}, {0x87, 0x1d}, {0x88, 0x16},
	{0x8d, 0x74}, {0x8e, 0x25}, {0x90, 0x36}, {0x92, 0x43}, {0x9d, 0x32},
	{0x9e, 0x81}, {0x9f, 0xf4}, {0xa0, 0xa0}, {0xa1, 0x04}, {0xa3, 0x2d},
	{0xa4, 0x01}, {0xb0, 0xc2}, {0xb1, 0x1e}, {0xb2, 0x10}, {0xb3, 0x20},
	{0xb4, 0x2d}, {0xb5, 0x1b}, {0xb6, 0x2e}, {0xb8, 0x13}, {0xba, 0x60},
	{0xbb, 0x62}, {0xbd, 0x78}, {0xbe, 0x55}, {0xbf, 0xa0}, {0xc4, 0xe7},
	{0xc5, 0x15}, {0xc6, 0x16}, {0xc7, 0xeb}, {0xc8, 0xe4}, {0xc9, 0x16},
	{0xca, 0x16}, {0xcb, 0xe9}, {0x22, 0xf8}, {0xfe, 0x02}, {0x01, 0x01},
	{0x02, 0x02}, {0x03, 0x20}, {0x04, 0x20}, {0x0a, 0x00}, {0x13, 0x10},
	{0x24, 0x00}, {0x28, 0x03}, {0xfe, 0x00}, {0xf2, 0x00}, {0xfe, 0x00},
	{0xfe, 0x00},
};

static int gc6133_read(u8 reg)
{
	u8 value = 0;
	int ret;

	ret = iReadRegI2CTiming(&reg, sizeof(reg), &value, sizeof(value),
				GC6133_I2C_ADDR, GC6133_I2C_SPEED);
	return ret < 0 ? ret : value;
}

static int gc6133_write(u8 reg, u8 value)
{
	u8 data[] = { reg, value };

	return iWriteRegI2CTiming(data, sizeof(data), GC6133_I2C_ADDR,
				  GC6133_I2C_SPEED);
}

static u32 gc6133_check_id(u32 *id)
{
	int i, ret;

	for (i = 0; i < 2; i++) {
		ret = gc6133_read(GC6133_REG_CHIP_ID);
		if (ret == GC6133_SENSOR_ID) {
			*id = ret;
			return ERROR_NONE;
		}
	}

	pr_info("gc6133: no sensor found, last result %d\n", ret);
	*id = 0xffffffff;
	return ERROR_SENSOR_CONNECT_FAIL;
}

static MUINT32 gc6133_open(void)
{
	unsigned int i;
	u32 id;

	if (gc6133_check_id(&id) != ERROR_NONE)
		return ERROR_SENSOR_CONNECT_FAIL;

	for (i = 0; i < ARRAY_SIZE(gc6133_init); i++)
		gc6133_write(gc6133_init[i][0], gc6133_init[i][1]);

	return ERROR_NONE;
}

static MUINT32 gc6133_get_info(enum MSDK_SCENARIO_ID_ENUM scenario,
			       MSDK_SENSOR_INFO_STRUCT *info,
			       MSDK_SENSOR_CONFIG_STRUCT *config)
{
	info->SensorClockFreq = 24;
	info->SensorClockPolarity = SENSOR_CLOCK_POLARITY_LOW;
	info->SensorClockFallingPolarity = SENSOR_CLOCK_POLARITY_LOW;
	info->SensorClockRisingCount = 0;
	info->SensorClockFallingCount = 2;
	info->SensorClockDividCount = 3;
	info->SensorPixelClockCount = 3;
	info->SensorDataLatchCount = 2;
	info->SensorDrivingCurrent = ISP_DRIVING_4MA;
	info->SensorMasterClockSwitch = 0;

	return ERROR_NONE;
}

static MUINT32
gc6133_get_resolution(MSDK_SENSOR_RESOLUTION_INFO_STRUCT *resolution)
{
	return ERROR_NONE;
}

static MUINT32 gc6133_feature_control(MSDK_SENSOR_FEATURE_ENUM feature,
				      MUINT8 *para, MUINT32 *para_len)
{
	switch (feature) {
	case SENSOR_FEATURE_CHECK_SENSOR_ID:
		gc6133_check_id((u32 *)para);
		break;
	case SENSOR_FEATURE_GET_AE_STATUS:
	case SENSOR_FEATURE_GET_Y_AVERAGE:
		gc6133_write(GC6133_REG_PAGE, 0);
		*(s32 *)para = gc6133_read(GC6133_REG_Y_AVERAGE);
		break;
	default:
		break;
	}

	return ERROR_NONE;
}

static MUINT32 gc6133_control(enum MSDK_SCENARIO_ID_ENUM scenario,
			      MSDK_SENSOR_EXPOSURE_WINDOW_STRUCT *window,
			      MSDK_SENSOR_CONFIG_STRUCT *config)
{
	return ERROR_NONE;
}

static MUINT32 gc6133_close(void)
{
	return ERROR_NONE;
}

static struct SENSOR_FUNCTION_STRUCT gc6133_func = {
	.SensorOpen = gc6133_open,
	.SensorGetInfo = gc6133_get_info,
	.SensorGetResolution = gc6133_get_resolution,
	.SensorFeatureControl = gc6133_feature_control,
	.SensorControl = gc6133_control,
	.SensorClose = gc6133_close,
};

UINT32 GC6133P740_MIPI_RAW_SensorInit(struct SENSOR_FUNCTION_STRUCT **func)
{
	if (func)
		*func = &gc6133_func;
	return ERROR_NONE;
}
