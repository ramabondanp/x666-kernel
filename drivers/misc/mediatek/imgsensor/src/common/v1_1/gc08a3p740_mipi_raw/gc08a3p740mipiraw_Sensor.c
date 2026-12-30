// SPDX-License-Identifier: GPL-2.0
/*
 * GalaxyCore GC08A3 8 MP front camera of the Infinix X666.
 *
 * All callbacks run with the sensor mutex of the imgsensor core held.
 */

#include <linux/delay.h>
#include <linux/i2c.h>
#include <linux/kernel.h>
#include <linux/string.h>
#include <linux/types.h>

#include "gc08a3_otp.h"
#include "kd_camera_typedef.h"
#include "kd_imgsensor.h"
#include "kd_imgsensor_define.h"
#include "kd_imgsensor_errcode.h"
#include "imgsensor_i2c.h"
#include "imgsensor_sensor_list.h"

#include "gc08a3p740_setting.h"

#define GC08A3_I2C_SPEED		400
#define GC08A3_BURST_REGS		255

#define GC08A3_REG_TEST_PATTERN		0x008c
#define GC08A3_REG_STREAMING		0x0100
#define GC08A3_REG_EXPOSURE		0x0202
#define GC08A3_REG_GAIN			0x0204
#define GC08A3_REG_FRAME_LENGTH		0x0340
#define GC08A3_REG_CHIP_ID		0x03f0

#define GC08A3_CHECKSUM			0xe5d32119
#define GC08A3_PCLK			280000000
#define GC08A3_LINE_LENGTH		3640
#define GC08A3_FRAME_LENGTH		2548
#define GC08A3_MARGIN			16
#define GC08A3_MIN_SHUTTER		2
#define GC08A3_MAX_FRAME_LENGTH		0xfffe

/* Gain is in units of 1/64 */
#define GC08A3_MIN_GAIN			64
#define GC08A3_MAX_GAIN			(16 * 64)

/* The one-time programmable memory is always read at this address */
#define GC08A3_OTP_I2C_ADDR		0x24
#define GC08A3_OTP_FLAG			0x15a0
#define GC08A3_OTP_MODULE_SIZE		8
#define GC08A3_OTP_AWB_SIZE		22
#define GC08A3_OTP_LSC_SIZE		1869
#define GC08A3_OTP_LSC_MIN_READ		1868

struct gc08a3_mode {
	u32 mipi_rate;
	const u16 (*regs)[2];
	unsigned int num_regs;
	struct SENSOR_WINSIZE_INFO_STRUCT crop;
};

#define GC08A3_REGS(table)	.regs = table, .num_regs = ARRAY_SIZE(table)

#define GC08A3_CROP_FULL						\
	{ 3264, 2448, 0, 0, 3264, 2448, 3264, 2448,			\
	  0, 0, 3264, 2448, 0, 0, 3264, 2448 }
#define GC08A3_CROP_BINNED						\
	{ 3264, 2448, 0, 0, 3264, 2448, 1632, 1224,			\
	  0, 0, 1632, 1224, 0, 0, 1632, 1224 }

/* Every mode runs at 30 fps with the same clock and frame size */
static const struct gc08a3_mode gc08a3_modes[] = {
	[MSDK_SCENARIO_ID_CAMERA_PREVIEW] = {
		.mipi_rate = 136800000,
		GC08A3_REGS(gc08a3_1632x1224),
		.crop = GC08A3_CROP_BINNED,
	},
	[MSDK_SCENARIO_ID_CAMERA_CAPTURE_JPEG] = {
		.mipi_rate = 280800000,
		GC08A3_REGS(gc08a3_3264x2448),
		.crop = GC08A3_CROP_FULL,
	},
	[MSDK_SCENARIO_ID_VIDEO_PREVIEW] = {
		.mipi_rate = 268800000,
		GC08A3_REGS(gc08a3_3264x2448),
		.crop = GC08A3_CROP_FULL,
	},
	[MSDK_SCENARIO_ID_HIGH_SPEED_VIDEO] = {
		.mipi_rate = 136800000,
		GC08A3_REGS(gc08a3_1632x1224),
		.crop = GC08A3_CROP_BINNED,
	},
	[MSDK_SCENARIO_ID_SLIM_VIDEO] = {
		.mipi_rate = 136800000,
		GC08A3_REGS(gc08a3_1632x1224),
		.crop = GC08A3_CROP_BINNED,
	},
};

/* The calibration is stored in one of two groups */
struct gc08a3_otp_group {
	u8 flag;
	u8 mask;
	u16 module;
	u16 awb;
	u16 lsc;
};

static const struct gc08a3_otp_group gc08a3_otp_groups[] = {
	{ 0x01, 0x03, 0x15c0, 0x1600, 0x16b0 },
	{ 0x07, 0x0f, 0x5118, 0x5158, 0x5208 },
};

static struct {
	u8 module_id;
	u8 flag;
	u8 awb[GC08A3_OTP_AWB_SIZE];
	u8 lsc[GC08A3_OTP_LSC_SIZE];
} gc08a3_otp;

static const u8 gc08a3_i2c_addrs[] = { 0x24, 0x25 };

static struct {
	u8 i2c_addr;
	u32 frame_length;
	u32 min_frame_length;
	u32 shutter;
	bool autoflicker;
} gc08a3 = {
	.i2c_addr = 0x24,
	.frame_length = GC08A3_FRAME_LENGTH,
	.min_frame_length = GC08A3_FRAME_LENGTH,
	.shutter = 0x480,
};

static u8 gc08a3_read_addr(u16 reg, u8 i2c_addr)
{
	u8 addr[] = { reg >> 8, reg };
	u8 value = 0;

	iReadRegI2C(addr, sizeof(addr), &value, sizeof(value), i2c_addr);
	return value;
}

static void gc08a3_write_addr(u16 reg, u8 value, u8 i2c_addr)
{
	u8 data[] = { reg >> 8, reg, value };

	iWriteRegI2C(data, sizeof(data), i2c_addr);
}

static u8 gc08a3_read8(u16 reg)
{
	return gc08a3_read_addr(reg, gc08a3.i2c_addr);
}

static void gc08a3_write8(u16 reg, u8 value)
{
	gc08a3_write_addr(reg, value, gc08a3.i2c_addr);
}

static void gc08a3_write16(u16 reg, u16 value)
{
	u8 data[] = { reg >> 8, reg, value >> 8, value };

	iWriteRegI2C(data, sizeof(data), gc08a3.i2c_addr);
}

static int gc08a3_write_table(const u16 (*regs)[2], unsigned int count)
{
	u8 data[GC08A3_BURST_REGS * 3];
	unsigned int i, len = 0;
	int ret;

	for (i = 0; i < count; i++) {
		data[len++] = regs[i][0] >> 8;
		data[len++] = regs[i][0];
		data[len++] = regs[i][1];

		if (len < sizeof(data) && i + 1 < count)
			continue;

		ret = iBurstWriteReg_multi(data, len, gc08a3.i2c_addr, 3,
					   GC08A3_I2C_SPEED);
		if (ret) {
			pr_err("gc08a3: register setup failed: %d\n", ret);
			return ret;
		}
		len = 0;
	}

	return 0;
}

static const struct gc08a3_mode *
gc08a3_get_mode(enum MSDK_SCENARIO_ID_ENUM scenario)
{
	if (scenario >= ARRAY_SIZE(gc08a3_modes))
		scenario = MSDK_SCENARIO_ID_CAMERA_PREVIEW;
	return &gc08a3_modes[scenario];
}

static void gc08a3_reset_timing(void)
{
	gc08a3.frame_length = GC08A3_FRAME_LENGTH;
	gc08a3.min_frame_length = GC08A3_FRAME_LENGTH;
	gc08a3.autoflicker = false;
}

static void gc08a3_write_frame_length(void)
{
	/* The sensor wants an even number of lines */
	gc08a3_write16(GC08A3_REG_FRAME_LENGTH, gc08a3.frame_length & ~1);
}

static void gc08a3_set_max_fps(u16 fps)
{
	u32 frame_length = GC08A3_PCLK / fps * 10 / GC08A3_LINE_LENGTH;

	gc08a3.frame_length = clamp_t(u32, frame_length,
				      gc08a3.min_frame_length,
				      GC08A3_MAX_FRAME_LENGTH);
	if (gc08a3.frame_length < GC08A3_MAX_FRAME_LENGTH)
		gc08a3_write_frame_length();
}

/* Frame rate in units of 0.1 fps, moved away from the mains frequency */
static u16 gc08a3_flicker_fps(void)
{
	u16 fps = GC08A3_PCLK / GC08A3_LINE_LENGTH * 10 / gc08a3.frame_length;

	if (gc08a3.autoflicker) {
		if (fps >= 297 && fps <= 305)
			return 296;
		if (fps >= 147 && fps <= 150)
			return 146;
	}
	return fps;
}

static u32 gc08a3_fit_shutter(u32 shutter, u32 frame_length)
{
	if (shutter > frame_length - GC08A3_MARGIN)
		frame_length = shutter + GC08A3_MARGIN;
	gc08a3.frame_length = min_t(u32, frame_length, GC08A3_MAX_FRAME_LENGTH);

	return clamp_t(u32, shutter, GC08A3_MIN_SHUTTER,
		       GC08A3_MAX_FRAME_LENGTH - GC08A3_MARGIN);
}

static void gc08a3_set_shutter(u32 shutter)
{
	u16 fps;

	gc08a3.shutter = shutter;
	shutter = gc08a3_fit_shutter(shutter, gc08a3.min_frame_length);

	fps = gc08a3_flicker_fps();
	if (gc08a3.autoflicker && (fps == 296 || fps == 146))
		gc08a3_set_max_fps(fps);
	else
		gc08a3_write_frame_length();

	gc08a3_write16(GC08A3_REG_EXPOSURE, shutter);
}

static void gc08a3_set_shutter_frame_length(u16 shutter, u16 frame_length)
{
	/* Keep the current length unless the HAL asks for one */
	if (frame_length <= 1)
		frame_length = gc08a3.frame_length;

	gc08a3.shutter = shutter;
	shutter = gc08a3_fit_shutter(shutter, frame_length);
	gc08a3_set_max_fps(gc08a3_flicker_fps());
	gc08a3_write16(GC08A3_REG_EXPOSURE, shutter);
}

static void gc08a3_set_gain(u16 gain)
{
	gain = clamp_t(u16, gain, GC08A3_MIN_GAIN, GC08A3_MAX_GAIN);
	gc08a3_write16(GC08A3_REG_GAIN, gain << 4);
}

static void gc08a3_set_scenario_fps(u32 fps)
{
	u32 frame_length;

	if (!fps)
		return;

	frame_length = GC08A3_PCLK / fps * 10 / GC08A3_LINE_LENGTH;
	gc08a3.frame_length = clamp_t(u32, frame_length, GC08A3_FRAME_LENGTH,
				      GC08A3_MAX_FRAME_LENGTH);
	gc08a3.min_frame_length = gc08a3.frame_length;
	if (gc08a3.frame_length > gc08a3.shutter &&
	    gc08a3.frame_length < GC08A3_MAX_FRAME_LENGTH)
		gc08a3_write_frame_length();
}

static void gc08a3_otp_write(u16 reg, u8 value)
{
	gc08a3_write_addr(reg, value, GC08A3_OTP_I2C_ADDR);
}

static void gc08a3_otp_power_on(void)
{
	static const u16 regs[][2] = {
		{0x0315, 0x80}, {0x031c, 0x60}, {0x0324, 0x44}, {0x0316, 0x09},
		{0x0a67, 0x80}, {0x0313, 0x00}, {0x0a53, 0x0e}, {0x0a65, 0x17},
		{0x0a68, 0xa1}, {0x0a47, 0x00}, {0x0a58, 0x00}, {0x0ace, 0x0c},
	};
	int i;

	for (i = 0; i < ARRAY_SIZE(regs); i++)
		gc08a3_otp_write(regs[i][0], regs[i][1]);
	usleep_range(10000, 10100);
}

static void gc08a3_otp_power_off(void)
{
	gc08a3_otp_write(0x0316, 0x01);
	gc08a3_otp_write(0x0a67, 0x00);
}

static void gc08a3_otp_read(u16 addr, u8 *buf, unsigned int len)
{
	gc08a3_otp_write(0x0313, 0x00);
	gc08a3_otp_write(0x0a69, addr >> 8);
	gc08a3_otp_write(0x0a6a, addr);
	gc08a3_otp_write(0x0313, 0x20);
	gc08a3_otp_write(0x0313, 0x12);

	while (len--)
		*buf++ = gc08a3_read_addr(0x0a6c, GC08A3_OTP_I2C_ADDR);
}

static void gc08a3_read_otp(void)
{
	const struct gc08a3_otp_group *group = NULL;
	u8 module[GC08A3_OTP_MODULE_SIZE];
	u8 flag, sum = 0;
	int i;

	memset(&gc08a3_otp, 0, sizeof(gc08a3_otp));

	gc08a3_otp_power_on();
	gc08a3_otp_read(GC08A3_OTP_FLAG, &flag, sizeof(flag));
	for (i = 0; i < ARRAY_SIZE(gc08a3_otp_groups); i++) {
		if ((flag & gc08a3_otp_groups[i].mask) ==
		    gc08a3_otp_groups[i].flag) {
			group = &gc08a3_otp_groups[i];
			break;
		}
	}
	if (!group) {
		pr_info("gc08a3: no calibration, flag 0x%02x\n", flag);
		goto out;
	}

	gc08a3_otp_read(group->module, module, sizeof(module));
	for (i = 0; i < GC08A3_OTP_MODULE_SIZE - 1; i++)
		sum += module[i];
	if (sum == module[i])
		gc08a3_otp.module_id = module[0];
	else
		pr_info("gc08a3: wrong module checksum\n");
	gc08a3_otp.flag = flag;

	gc08a3_otp_read(group->awb, gc08a3_otp.awb, sizeof(gc08a3_otp.awb));
	gc08a3_otp_read(group->lsc, gc08a3_otp.lsc, sizeof(gc08a3_otp.lsc));
out:
	gc08a3_otp_power_off();
}

/* Hands the calibration to the cam_cal driver, which reads it by size */
unsigned int gc08a3_read_region(struct i2c_client *client, unsigned int addr,
				unsigned char *data, unsigned int size)
{
	if (size == 1) {
		if (addr == gc08a3_otp_groups[0].module ||
		    addr == gc08a3_otp_groups[1].module)
			*data = gc08a3_otp.module_id;
		else
			*data = gc08a3_otp.flag;
	} else if (size == GC08A3_OTP_AWB_SIZE) {
		memcpy(data, gc08a3_otp.awb, size);
	} else if (size >= GC08A3_OTP_LSC_MIN_READ &&
		   size <= GC08A3_OTP_LSC_SIZE) {
		memcpy(data, gc08a3_otp.lsc, size);
	} else {
		return 0;
	}

	return size;
}

static bool gc08a3_detect(void)
{
	int i, retry;
	u16 id;

	for (i = 0; i < ARRAY_SIZE(gc08a3_i2c_addrs); i++) {
		gc08a3.i2c_addr = gc08a3_i2c_addrs[i];
		for (retry = 0; retry < 2; retry++) {
			id = gc08a3_read8(GC08A3_REG_CHIP_ID) << 8;
			id |= gc08a3_read8(GC08A3_REG_CHIP_ID + 1);
			if (id == GC08A3_SENSOR_ID)
				return true;
		}
	}

	pr_info("gc08a3: no sensor found, last ID 0x%04x\n", id);
	return false;
}

static void gc08a3_check_id(u32 *id)
{
	if (!gc08a3_detect()) {
		*id = 0xffffffff;
		return;
	}

	*id = GC08A3_SENSOR_ID;
	gc08a3_read_otp();
}

static MUINT32 gc08a3_open(void)
{
	if (!gc08a3_detect())
		return ERROR_SENSOR_CONNECT_FAIL;
	if (gc08a3_write_table(gc08a3_init, ARRAY_SIZE(gc08a3_init)))
		return ERROR_SENSOR_CONNECT_FAIL;

	gc08a3_reset_timing();
	gc08a3.shutter = 0x480;

	return ERROR_NONE;
}

static MUINT32 gc08a3_get_info(enum MSDK_SCENARIO_ID_ENUM scenario,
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
	info->SensorHsyncPolarity = SENSOR_CLOCK_POLARITY_LOW;
	info->SensorVsyncPolarity = SENSOR_CLOCK_POLARITY_LOW;
	info->SensorInterruptDelayLines = 4;
	info->SensorResetActiveHigh = FALSE;
	info->SensorResetDelayCount = 5;
	info->SensroInterfaceType = SENSOR_INTERFACE_TYPE_MIPI;
	info->SensorOutputDataFormat = SENSOR_OUTPUT_FORMAT_RAW_B;
	info->SensorMIPILaneNumber = SENSOR_MIPI_4_LANE;
	info->CaptureDelayFrame = 2;
	info->PreviewDelayFrame = 2;
	info->VideoDelayFrame = 2;
	info->HighSpeedVideoDelayFrame = 2;
	info->SlimVideoDelayFrame = 2;
	info->SensorGrabStartX = 0;
	info->SensorGrabStartY = 0;
	info->SensorDrivingCurrent = ISP_DRIVING_4MA;
	info->SensorMasterClockSwitch = 0;
	info->AEShutDelayFrame = 0;
	info->AESensorGainDelayFrame = 0;
	info->AEISPGainDelayFrame = 2;
	info->FrameTimeDelayFrame = 2;
	info->MIPIDataLowPwr2HighSpeedTermDelayCount = 0;
	info->MIPIDataLowPwr2HighSpeedSettleDelayCount = 85;
	info->MIPICLKLowPwr2HighSpeedTermDelayCount = 0;
	info->SensorWidthSampling = 0;
	info->SensorHightSampling = 0;
	info->SensorPacketECCOrder = 1;
	info->MIPIsensorType = MIPI_OPHY_NCSI2;
	info->SensorModeNum = ARRAY_SIZE(gc08a3_modes);
	info->IHDR_Support = 0;
	info->IHDR_LE_FirstLine = 0;
	info->TEMPERATURE_SUPPORT = 0;
	info->SettleDelayMode = MIPI_SETTLEDELAY_AUTO;

	return ERROR_NONE;
}

static MUINT32
gc08a3_get_resolution(MSDK_SENSOR_RESOLUTION_INFO_STRUCT *resolution)
{
	resolution->SensorPreviewWidth = 1632;
	resolution->SensorPreviewHeight = 1224;
	resolution->SensorFullWidth = 3264;
	resolution->SensorFullHeight = 2448;
	resolution->SensorVideoWidth = 3264;
	resolution->SensorVideoHeight = 2448;
	resolution->SensorHighSpeedVideoWidth = 1632;
	resolution->SensorHighSpeedVideoHeight = 1224;
	resolution->SensorSlimVideoWidth = 1632;
	resolution->SensorSlimVideoHeight = 1224;

	return ERROR_NONE;
}

static MUINT32 gc08a3_control(enum MSDK_SCENARIO_ID_ENUM scenario,
			      MSDK_SENSOR_EXPOSURE_WINDOW_STRUCT *window,
			      MSDK_SENSOR_CONFIG_STRUCT *config)
{
	const struct gc08a3_mode *mode = gc08a3_get_mode(scenario);

	gc08a3_reset_timing();
	if (gc08a3_write_table(mode->regs, mode->num_regs))
		return ERROR_SENSOR_CONNECT_FAIL;
	if (scenario >= ARRAY_SIZE(gc08a3_modes))
		return ERROR_INVALID_SCENARIO_ID;

	return ERROR_NONE;
}

/* Results that do not fit are written through a pointer in the second word */
static void *gc08a3_out(const unsigned long long *para)
{
	return (void *)(uintptr_t)para[1];
}

static MUINT32 gc08a3_feature_control(MSDK_SENSOR_FEATURE_ENUM feature,
				      MUINT8 *para, MUINT32 *para_len)
{
	MSDK_SENSOR_REG_INFO_STRUCT *reg = (void *)para;
	unsigned long long *para64 = (void *)para;
	u32 *para32 = (void *)para;
	u16 *para16 = (void *)para;
	const struct gc08a3_mode *mode;

	switch (feature) {
	case SENSOR_FEATURE_GET_PERIOD:
		para16[0] = GC08A3_LINE_LENGTH;
		para16[1] = gc08a3.frame_length;
		*para_len = 4;
		break;
	case SENSOR_FEATURE_GET_PIXEL_CLOCK_FREQ:
		*para32 = GC08A3_PCLK;
		*para_len = 4;
		break;
	case SENSOR_FEATURE_SET_ESHUTTER:
		gc08a3_set_shutter(*para32);
		break;
	case SENSOR_FEATURE_SET_GAIN:
		gc08a3_set_gain(*para16);
		break;
	case SENSOR_FEATURE_SET_REGISTER:
		gc08a3_write8(reg->RegAddr, reg->RegData);
		break;
	case SENSOR_FEATURE_GET_REGISTER:
		reg->RegData = gc08a3_read8(reg->RegAddr);
		break;
	case SENSOR_FEATURE_GET_LENS_DRIVER_ID:
		*para32 = LENS_DRIVER_ID_DO_NOT_CARE;
		*para_len = 4;
		break;
	case SENSOR_FEATURE_CHECK_SENSOR_ID:
		gc08a3_check_id(para32);
		break;
	case SENSOR_FEATURE_SET_AUTO_FLICKER_MODE:
		gc08a3.autoflicker = *para;
		break;
	case SENSOR_FEATURE_SET_TEST_PATTERN:
		gc08a3_write8(GC08A3_REG_TEST_PATTERN, !!*para);
		break;
	case SENSOR_FEATURE_GET_TEST_PATTERN_CHECKSUM_VALUE:
		*para32 = GC08A3_CHECKSUM;
		*para_len = 4;
		break;
	case SENSOR_FEATURE_SET_SHUTTER_FRAME_TIME:
		gc08a3_set_shutter_frame_length(para64[0], para64[1]);
		break;
	case SENSOR_FEATURE_SET_STREAMING_SUSPEND:
		gc08a3_write8(GC08A3_REG_STREAMING, 0);
		break;
	case SENSOR_FEATURE_SET_STREAMING_RESUME:
		if (para64[0])
			gc08a3_set_shutter(para64[0]);
		gc08a3_write8(GC08A3_REG_STREAMING, 1);
		break;
	case SENSOR_FEATURE_SET_MAX_FRAME_RATE_BY_SCENARIO:
		gc08a3_set_scenario_fps(para64[1]);
		break;
	case SENSOR_FEATURE_GET_BINNING_TYPE:
		*para32 = 1;
		*para_len = 4;
		break;
	case SENSOR_FEATURE_GET_GAIN_RANGE_BY_SCENARIO:
		para64[1] = GC08A3_MIN_GAIN;
		para64[2] = GC08A3_MAX_GAIN;
		break;
	case SENSOR_FEATURE_GET_BASE_GAIN_ISO_AND_STEP:
		para64[0] = 100;
		para64[1] = 1;
		para64[2] = 4;
		break;
	case SENSOR_FEATURE_GET_MIN_SHUTTER_BY_SCENARIO:
		para64[1] = GC08A3_MIN_SHUTTER;
		para64[2] = 1;
		break;
	case SENSOR_FEATURE_GET_FRAME_CTRL_INFO_BY_SCENARIO:
		para64[1] = 1;
		para64[2] = GC08A3_MARGIN;
		break;
	case SENSOR_FEATURE_GET_DEFAULT_FRAME_RATE_BY_SCENARIO:
		if (para64[0] < ARRAY_SIZE(gc08a3_modes))
			*(u32 *)gc08a3_out(para64) = 300;
		break;
	case SENSOR_FEATURE_GET_CROP_INFO:
		mode = gc08a3_get_mode(para64[0]);
		memcpy(gc08a3_out(para64), &mode->crop, sizeof(mode->crop));
		break;
	case SENSOR_FEATURE_GET_MIPI_PIXEL_RATE:
		*(u32 *)gc08a3_out(para64) =
			gc08a3_get_mode(para64[0])->mipi_rate;
		break;
	case SENSOR_FEATURE_GET_PIXEL_CLOCK_FREQ_BY_SCENARIO:
		*(u32 *)gc08a3_out(para64) = GC08A3_PCLK;
		break;
	case SENSOR_FEATURE_GET_PERIOD_BY_SCENARIO:
		*(u32 *)gc08a3_out(para64) =
			GC08A3_FRAME_LENGTH << 16 | GC08A3_LINE_LENGTH;
		break;
	case SENSOR_FEATURE_GET_AWB_REQ_BY_SCENARIO:
		*(u32 *)gc08a3_out(para64) = 0;
		break;
	default:
		break;
	}

	return ERROR_NONE;
}

static MUINT32 gc08a3_close(void)
{
	return ERROR_NONE;
}

static struct SENSOR_FUNCTION_STRUCT gc08a3_func = {
	.SensorOpen = gc08a3_open,
	.SensorGetInfo = gc08a3_get_info,
	.SensorGetResolution = gc08a3_get_resolution,
	.SensorFeatureControl = gc08a3_feature_control,
	.SensorControl = gc08a3_control,
	.SensorClose = gc08a3_close,
};

UINT32 GC08A3P740_MIPI_RAW_SensorInit(struct SENSOR_FUNCTION_STRUCT **func)
{
	if (func)
		*func = &gc08a3_func;
	return ERROR_NONE;
}
