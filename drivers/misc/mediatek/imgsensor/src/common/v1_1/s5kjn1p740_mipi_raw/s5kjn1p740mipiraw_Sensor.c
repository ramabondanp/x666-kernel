// SPDX-License-Identifier: GPL-2.0
/*
 * Samsung S5KJN1 50 MP main camera of the Infinix X666.
 *
 * All callbacks run with the sensor mutex of the imgsensor core held.
 */

#include <linux/delay.h>
#include <linux/kernel.h>
#include <linux/string.h>
#include <linux/types.h>

#include "kd_camera_typedef.h"
#include "kd_imgsensor.h"
#include "kd_imgsensor_define.h"
#include "kd_imgsensor_errcode.h"
#include "imgsensor_i2c.h"
#include "imgsensor_sensor_list.h"

#include "s5kjn1p740_setting.h"

#define S5KJN1_BURST_SPEED		1000
#define S5KJN1_BURST_REGS		255

#define S5KJN1_REG_CHIP_ID		0x0000
#define S5KJN1_REG_FRAME_COUNT		0x0005
#define S5KJN1_REG_STREAMING		0x0100
#define S5KJN1_REG_ORIENTATION		0x0101
#define S5KJN1_REG_EXPOSURE		0x0202
#define S5KJN1_REG_GAIN			0x0204
#define S5KJN1_REG_FRAME_LENGTH		0x0340
#define S5KJN1_REG_LINE_LENGTH		0x0342
#define S5KJN1_REG_LONG_EXPOSURE	0x0702
#define S5KJN1_REG_LONG_FRAME		0x0704

#define S5KJN1_CHECKSUM			0xef23676a
#define S5KJN1_MARGIN			4
#define S5KJN1_MIN_SHUTTER		4
#define S5KJN1_LONG_SHUTTER		0xfffc
#define S5KJN1_MAX_FRAME_LENGTH		0xffff
#define S5KJN1_EXPOSURE_START_NS	2160000

/* Gain is in units of 1/64 */
#define S5KJN1_MIN_GAIN			64
#define S5KJN1_MAX_GAIN			(64 * 64)
#define S5KJN1_MAX_GAIN_FULL		(16 * 64)

#define S5KJN1_EEPROM_ADDR		0xa0
#define S5KJN1_4CELL_OFFSET		0x1a41
#define S5KJN1_4CELL_SIZE		8006
#define S5KJN1_EEPROM_CHUNK		255

struct s5kjn1_mode {
	u32 pclk;
	u16 line_length;
	u16 frame_length;
	u16 max_fps;		/* in units of 0.1 fps */
	u32 mipi_rate;
	const u16 (*regs)[2];
	unsigned int num_regs;
	struct SENSOR_WINSIZE_INFO_STRUCT crop;
};

#define S5KJN1_REGS(table)	.regs = table, .num_regs = ARRAY_SIZE(table)

static const struct s5kjn1_mode s5kjn1_modes[] = {
	[MSDK_SCENARIO_ID_CAMERA_PREVIEW] = {
		.pclk = 560000000,
		.line_length = 4584,
		.frame_length = 4054,
		.max_fps = 300,
		.mipi_rate = 662400000,
		S5KJN1_REGS(s5kjn1_binning_30fps),
		.crop = { 8160, 6144, 0, 0, 8160, 6144, 4080, 3072,
			  0, 0, 4080, 3072, 0, 0, 4080, 3072 },
	},
	[MSDK_SCENARIO_ID_CAMERA_CAPTURE_JPEG] = {
		.pclk = 560000000,
		.line_length = 4584,
		.frame_length = 4054,
		.max_fps = 300,
		.mipi_rate = 662400000,
		S5KJN1_REGS(s5kjn1_binning_30fps),
		.crop = { 8160, 6144, 0, 0, 8160, 6144, 4080, 3072,
			  0, 0, 4080, 3072, 0, 0, 4080, 3072 },
	},
	[MSDK_SCENARIO_ID_VIDEO_PREVIEW] = {
		.pclk = 544000000,
		.line_length = 5200,
		.frame_length = 3486,
		.max_fps = 300,
		.mipi_rate = 547200000,
		S5KJN1_REGS(s5kjn1_video_30fps),
		.crop = { 8160, 6144, 0, 0, 8160, 6144, 4080, 3072,
			  0, 0, 4080, 3072, 0, 0, 4080, 3072 },
	},
	[MSDK_SCENARIO_ID_HIGH_SPEED_VIDEO] = {
		.pclk = 600000000,
		.line_length = 2848,
		.frame_length = 1754,
		.max_fps = 1200,
		.mipi_rate = 652800000,
		S5KJN1_REGS(s5kjn1_video_120fps),
		.crop = { 8160, 6144, 0, 0, 8160, 6144, 2040, 1536,
			  0, 0, 2040, 1536, 0, 0, 2040, 1536 },
	},
	[MSDK_SCENARIO_ID_SLIM_VIDEO] = {
		.pclk = 600000000,
		.line_length = 2096,
		.frame_length = 1192,
		.max_fps = 2400,
		.mipi_rate = 547200000,
		S5KJN1_REGS(s5kjn1_video_240fps),
		.crop = { 8160, 6144, 1520, 1632, 5120, 2880, 1280, 720,
			  0, 0, 1280, 720, 0, 0, 1280, 720 },
	},
	[MSDK_SCENARIO_ID_CUSTOM1] = {
		.pclk = 560000000,
		.line_length = 4096,
		.frame_length = 2274,
		.max_fps = 600,
		.mipi_rate = 700800000,
		S5KJN1_REGS(s5kjn1_uhd_60fps),
		.crop = { 8160, 6144, 240, 912, 7680, 4320, 3840, 2160,
			  0, 0, 3840, 2160, 0, 0, 3840, 2160 },
	},
	[MSDK_SCENARIO_ID_CUSTOM2] = {
		.pclk = 560000000,
		.line_length = 4584,
		.frame_length = 4054,
		.max_fps = 300,
		.mipi_rate = 662400000,
		S5KJN1_REGS(s5kjn1_binning_30fps),
		.crop = { 8160, 6144, 0, 0, 8160, 6144, 4080, 3072,
			  0, 0, 4080, 3072, 0, 0, 4080, 3072 },
	},
	[MSDK_SCENARIO_ID_CUSTOM3] = {
		.pclk = 560000000,
		.line_length = 8688,
		.frame_length = 6400,
		.max_fps = 100,
		.mipi_rate = 556800000,
		S5KJN1_REGS(s5kjn1_full_10fps),
		.crop = { 8160, 6144, 0, 0, 8160, 6144, 8160, 6144,
			  0, 0, 8160, 6144, 0, 0, 8160, 6144 },
	},
};

static const struct SET_PD_BLOCK_INFO_T s5kjn1_pd_info = {
	.i4OffsetX = 8,
	.i4OffsetY = 8,
	.i4PitchX = 8,
	.i4PitchY = 8,
	.i4PairNum = 4,
	.i4SubBlkW = 8,
	.i4SubBlkH = 2,
	.i4PosL = { {11, 8}, {9, 11}, {13, 12}, {15, 15} },
	.i4PosR = { {10, 8}, {8, 11}, {12, 12}, {14, 15} },
	.iMirrorFlip = 0,
	.i4BlockNumX = 508,
	.i4BlockNumY = 382,
};

/* Phase detection data is sent on virtual channel 1 in these modes */
static const struct SENSOR_VC_INFO_STRUCT s5kjn1_vc_info = {
	.VC_Num = 2,
	.VC_PixelNum = 10,
	.EXPO_Ratio = 8,
	.ODValue = 64,
	.VC0_ID = 0,
	.VC0_DataType = 0x2b,
	.VC0_SIZEH = 4080,
	.VC0_SIZEV = 3072,
	.VC1_ID = 1,
	.VC1_DataType = 0x30,
	.VC1_SIZEH = 636,
	.VC1_SIZEV = 3056,
	.VC2_ID = 1,
	.VC2_DataType = 0x30,
	.VC2_SIZEH = 636,
	.VC2_SIZEV = 3056,
	.VC3_ID = 3,
};

static const u8 s5kjn1_i2c_addrs[] = { 0x20, 0x5a };

/* Remosaic calibration as the HAL expects it, starting with its size */
struct s5kjn1_4cell {
	u16 size;
	u8 data[S5KJN1_4CELL_SIZE];
};

static struct {
	enum MSDK_SCENARIO_ID_ENUM scenario;
	u8 i2c_addr;
	u32 pclk;
	u32 line_length;
	u32 frame_length;
	u32 min_frame_length;
	u32 shutter;
	u16 fps;		/* in units of 0.1 fps */
	bool autoflicker;
	u32 sync_mode;
	bool fourcell_valid;
	struct s5kjn1_4cell fourcell;
} s5kjn1 = {
	.i2c_addr = 0x20,
	.shutter = 0x200,
	.fps = 300,
	.sync_mode = 1,
};

static u8 s5kjn1_read8(u16 reg)
{
	u8 addr[] = { reg >> 8, reg };
	u8 value = 0;

	iReadRegI2C(addr, sizeof(addr), &value, sizeof(value),
		    s5kjn1.i2c_addr);
	return value;
}

static void s5kjn1_write8(u16 reg, u8 value)
{
	u8 data[] = { reg >> 8, reg, value };

	iWriteRegI2C(data, sizeof(data), s5kjn1.i2c_addr);
}

static void s5kjn1_write16(u16 reg, u16 value)
{
	u8 data[] = { reg >> 8, reg, value >> 8, value };

	iWriteRegI2C(data, sizeof(data), s5kjn1.i2c_addr);
}

static int s5kjn1_write_table(const u16 (*regs)[2], unsigned int count)
{
	u8 data[S5KJN1_BURST_REGS * 4];
	unsigned int i, len = 0;
	int ret, retry;

	for (i = 0; i < count; i++) {
		data[len++] = regs[i][0] >> 8;
		data[len++] = regs[i][0];
		data[len++] = regs[i][1] >> 8;
		data[len++] = regs[i][1];

		if (len < sizeof(data) && i + 1 < count)
			continue;

		for (retry = 0; retry < 3; retry++) {
			ret = iBurstWriteReg_multi(data, len, s5kjn1.i2c_addr,
						   4, S5KJN1_BURST_SPEED);
			if (!ret)
				break;
		}
		if (ret) {
			pr_err("s5kjn1: register setup failed: %d\n", ret);
			return ret;
		}
		len = 0;
	}

	return 0;
}

static const struct s5kjn1_mode *
s5kjn1_get_mode(enum MSDK_SCENARIO_ID_ENUM scenario)
{
	if (scenario >= ARRAY_SIZE(s5kjn1_modes))
		scenario = MSDK_SCENARIO_ID_CAMERA_PREVIEW;
	return &s5kjn1_modes[scenario];
}

static void s5kjn1_use_mode(enum MSDK_SCENARIO_ID_ENUM scenario)
{
	const struct s5kjn1_mode *mode = s5kjn1_get_mode(scenario);

	s5kjn1.scenario = scenario;
	s5kjn1.pclk = mode->pclk;
	s5kjn1.line_length = mode->line_length;
	s5kjn1.frame_length = mode->frame_length;
	s5kjn1.min_frame_length = mode->frame_length;
	s5kjn1.autoflicker = false;
}

static void s5kjn1_write_frame_size(void)
{
	s5kjn1_write16(S5KJN1_REG_FRAME_LENGTH, s5kjn1.frame_length);
	s5kjn1_write16(S5KJN1_REG_LINE_LENGTH, s5kjn1.line_length);
}

static void s5kjn1_set_max_fps(u16 fps, bool update_min)
{
	u32 frame_length = s5kjn1.pclk / fps * 10 / s5kjn1.line_length;

	frame_length = max(frame_length, s5kjn1.min_frame_length);
	s5kjn1.frame_length = min_t(u32, frame_length, S5KJN1_MAX_FRAME_LENGTH);
	if (update_min)
		s5kjn1.min_frame_length = s5kjn1.frame_length;

	s5kjn1_write_frame_size();
}

static void s5kjn1_set_shutter(u32 shutter)
{
	u32 frame_length = s5kjn1.min_frame_length;
	u32 fps, lines;

	s5kjn1.shutter = shutter;

	if (shutter > frame_length - S5KJN1_MARGIN)
		frame_length = shutter + S5KJN1_MARGIN;
	s5kjn1.frame_length = min_t(u32, frame_length, S5KJN1_MAX_FRAME_LENGTH);
	shutter = max_t(u32, shutter, S5KJN1_MIN_SHUTTER);

	if (s5kjn1.autoflicker) {
		fps = s5kjn1.pclk / s5kjn1.line_length * 10 /
		      s5kjn1.frame_length;
		/* Stay clear of the frequency of the mains */
		if (fps >= 297 && fps <= 305)
			s5kjn1_set_max_fps(296, false);
		else if (fps >= 147 && fps <= 150)
			s5kjn1_set_max_fps(146, false);
	}

	if (shutter < S5KJN1_LONG_SHUTTER) {
		s5kjn1_write16(S5KJN1_REG_FRAME_LENGTH, s5kjn1.frame_length);
		s5kjn1_write16(S5KJN1_REG_EXPOSURE, shutter);
		s5kjn1_write16(S5KJN1_REG_LONG_EXPOSURE, 0);
		s5kjn1_write16(S5KJN1_REG_LONG_FRAME, 0);
	} else {
		/*
		 * The sensor multiplies both times by 64 here, so a second
		 * takes 1908 lines. The HAL counts 100000 lines per second.
		 */
		lines = shutter / 10000 * 1908 / 10;
		s5kjn1_write16(S5KJN1_REG_FRAME_LENGTH, lines + 3);
		s5kjn1_write16(S5KJN1_REG_EXPOSURE, lines);
		s5kjn1_write16(S5KJN1_REG_LONG_EXPOSURE, 0x0600);
		s5kjn1_write16(S5KJN1_REG_LONG_FRAME, 0x0600);
	}
}

static void s5kjn1_set_shutter_frame_length(u16 shutter, u16 frame_length)
{
	enum MSDK_SCENARIO_ID_ENUM base = MSDK_SCENARIO_ID_CUSTOM1;

	if (s5kjn1.scenario == MSDK_SCENARIO_ID_CAMERA_CAPTURE_JPEG)
		base = MSDK_SCENARIO_ID_CAMERA_CAPTURE_JPEG;

	s5kjn1.frame_length = max(frame_length,
				  s5kjn1_modes[base].frame_length);
	s5kjn1.min_frame_length = s5kjn1.frame_length;
	s5kjn1_set_shutter(shutter);
}

static void s5kjn1_set_gain(u16 gain)
{
	u16 max_gain = S5KJN1_MAX_GAIN;

	if (s5kjn1.scenario == MSDK_SCENARIO_ID_CUSTOM3)
		max_gain = S5KJN1_MAX_GAIN_FULL;

	gain = clamp_t(u16, gain, S5KJN1_MIN_GAIN, max_gain);
	s5kjn1_write16(S5KJN1_REG_GAIN, gain / 2);
}

static void s5kjn1_set_video_mode(u16 fps)
{
	if (!fps)
		return;

	if (s5kjn1.autoflicker && fps == 300)
		fps = 296;
	else if (s5kjn1.autoflicker && fps == 150)
		fps = 146;
	s5kjn1.fps = fps;
	s5kjn1_set_max_fps(fps, true);
}

static void s5kjn1_set_scenario_fps(enum MSDK_SCENARIO_ID_ENUM scenario,
				    u32 fps)
{
	const struct s5kjn1_mode *mode = s5kjn1_get_mode(scenario);
	u32 frame_length;

	if (!fps)
		return;

	frame_length = mode->pclk / fps * 10 / mode->line_length;
	s5kjn1.frame_length = clamp_t(u32, frame_length, mode->frame_length,
				      S5KJN1_MAX_FRAME_LENGTH);
	s5kjn1.min_frame_length = s5kjn1.frame_length;

	/* The custom modes take the new length with the next exposure */
	if (scenario < MSDK_SCENARIO_ID_CUSTOM1 &&
	    s5kjn1.frame_length > s5kjn1.shutter)
		s5kjn1_write_frame_size();
}

static void s5kjn1_set_test_pattern(bool enable)
{
	static const u16 regs[][2] = {
		{0x3202, 0x0080}, {0x3204, 0x0080}, {0x3206, 0x0080},
		{0x3208, 0x0080}, {0x3232, 0x0000}, {0x3234, 0x0000},
		{0x32a0, 0x0100}, {0x3300, 0x0001}, {0x3400, 0x0001},
		{0x3402, 0x4e00}, {0x3268, 0x0000}, {0x0600, 0x0002},
	};
	int i;

	for (i = 0; i < ARRAY_SIZE(regs); i++)
		s5kjn1_write16(regs[i][0], enable ? regs[i][1] : 0);
}

static void s5kjn1_stop_streaming(void)
{
	unsigned int i, timeout = 10000 / max_t(u16, s5kjn1.fps, 1) + 1;

	s5kjn1_write8(S5KJN1_REG_STREAMING, 0);
	mdelay(3);

	/* The frame counter reads 0xff once the last frame has been sent */
	for (i = 0; i < timeout; i++) {
		if (s5kjn1_read8(S5KJN1_REG_FRAME_COUNT) == 0xff)
			break;
		mdelay(1);
	}
}

static bool s5kjn1_read_4cell(void)
{
	unsigned int done, len;
	u16 offset;
	u8 addr[2];

	s5kjn1.fourcell_valid = false;
	for (done = 0; done < S5KJN1_4CELL_SIZE; done += len) {
		len = min_t(unsigned int, S5KJN1_4CELL_SIZE - done,
			    S5KJN1_EEPROM_CHUNK);
		offset = S5KJN1_4CELL_OFFSET + done;
		addr[0] = offset >> 8;
		addr[1] = offset;
		if (iReadRegI2C(addr, sizeof(addr),
				&s5kjn1.fourcell.data[done], len,
				S5KJN1_EEPROM_ADDR) < 0) {
			pr_err("s5kjn1: cannot read the EEPROM\n");
			return false;
		}
	}
	s5kjn1.fourcell_valid = true;

	return true;
}

static void s5kjn1_get_4cell(void *buf)
{
	if (!s5kjn1.fourcell_valid && !s5kjn1_read_4cell())
		return;

	s5kjn1.fourcell.size = S5KJN1_4CELL_SIZE;
	if (buf)
		memcpy(buf, &s5kjn1.fourcell, sizeof(s5kjn1.fourcell));
}

static bool s5kjn1_detect(void)
{
	int i, retry;
	u16 id;

	for (i = 0; i < ARRAY_SIZE(s5kjn1_i2c_addrs); i++) {
		s5kjn1.i2c_addr = s5kjn1_i2c_addrs[i];
		for (retry = 0; retry < 2; retry++) {
			id = s5kjn1_read8(S5KJN1_REG_CHIP_ID) << 8;
			id |= s5kjn1_read8(S5KJN1_REG_CHIP_ID + 1);
			if (id == S5KJN1_SENSOR_ID)
				return true;
		}
	}

	pr_info("s5kjn1: no sensor found, last ID 0x%04x\n", id);
	return false;
}

static void s5kjn1_check_id(u32 *id)
{
	if (!s5kjn1_detect()) {
		*id = 0xffffffff;
		return;
	}

	*id = S5KJN1_SENSOR_ID;
	if (!s5kjn1.fourcell_valid)
		s5kjn1_read_4cell();
}

static MUINT32 s5kjn1_open(void)
{
	if (!s5kjn1_detect())
		return ERROR_SENSOR_CONNECT_FAIL;

	s5kjn1_write16(0x6028, 0x4000);
	s5kjn1_write16(0x0000, 0x0003);
	s5kjn1_write16(0x0000, 0x38e1);
	s5kjn1_write16(0x001e, 0x0007);
	s5kjn1_write16(0x6028, 0x4000);
	s5kjn1_write16(0x6010, 0x0001);
	usleep_range(5000, 5100);
	s5kjn1_write16(0x6226, 0x0001);
	usleep_range(10000, 10100);
	if (s5kjn1_write_table(s5kjn1_init, ARRAY_SIZE(s5kjn1_init)))
		return ERROR_SENSOR_CONNECT_FAIL;

	s5kjn1_use_mode(MSDK_SCENARIO_ID_CAMERA_PREVIEW);
	s5kjn1.fps = 300;

	return ERROR_NONE;
}

static MUINT32 s5kjn1_get_info(enum MSDK_SCENARIO_ID_ENUM scenario,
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
	info->SensorOutputDataFormat = SENSOR_OUTPUT_FORMAT_RAW_4CELL_BAYER_Gb;
	info->SensorMIPILaneNumber = SENSOR_MIPI_4_LANE;
	info->CaptureDelayFrame = 2;
	info->PreviewDelayFrame = 1;
	info->VideoDelayFrame = 2;
	info->HighSpeedVideoDelayFrame = 2;
	info->SlimVideoDelayFrame = 2;
	info->Custom1DelayFrame = 2;
	info->Custom2DelayFrame = 2;
	info->Custom3DelayFrame = 2;
	info->Custom4DelayFrame = 2;
	info->Custom5DelayFrame = 2;
	info->SensorGrabStartX = 0;
	info->SensorGrabStartY = 0;
	info->SensorDrivingCurrent = ISP_DRIVING_6MA;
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
	info->SensorModeNum = ARRAY_SIZE(s5kjn1_modes);
	info->IHDR_Support = 0;
	info->IHDR_LE_FirstLine = 0;
	info->TEMPERATURE_SUPPORT = 0;
	info->SettleDelayMode = MIPI_SETTLEDELAY_AUTO;
	info->PDAF_Support = 2;

	return ERROR_NONE;
}

static MUINT32
s5kjn1_get_resolution(MSDK_SENSOR_RESOLUTION_INFO_STRUCT *resolution)
{
	const struct s5kjn1_mode *mode = s5kjn1_modes;

#define S5KJN1_SIZE(name, scenario)					\
	do {								\
		resolution->Sensor##name##Width = mode[scenario].crop.w2_tg_size; \
		resolution->Sensor##name##Height = mode[scenario].crop.h2_tg_size; \
	} while (0)

	S5KJN1_SIZE(Preview, MSDK_SCENARIO_ID_CAMERA_PREVIEW);
	S5KJN1_SIZE(Full, MSDK_SCENARIO_ID_CAMERA_CAPTURE_JPEG);
	S5KJN1_SIZE(Video, MSDK_SCENARIO_ID_VIDEO_PREVIEW);
	S5KJN1_SIZE(HighSpeedVideo, MSDK_SCENARIO_ID_HIGH_SPEED_VIDEO);
	S5KJN1_SIZE(SlimVideo, MSDK_SCENARIO_ID_SLIM_VIDEO);
	S5KJN1_SIZE(Custom1, MSDK_SCENARIO_ID_CUSTOM1);
	S5KJN1_SIZE(Custom2, MSDK_SCENARIO_ID_CUSTOM2);
	S5KJN1_SIZE(Custom3, MSDK_SCENARIO_ID_CUSTOM3);

	return ERROR_NONE;
}

static MUINT32 s5kjn1_control(enum MSDK_SCENARIO_ID_ENUM scenario,
			      MSDK_SENSOR_EXPOSURE_WINDOW_STRUCT *window,
			      MSDK_SENSOR_CONFIG_STRUCT *config)
{
	MUINT32 ret = ERROR_NONE;
	const struct s5kjn1_mode *mode;

	if (scenario >= ARRAY_SIZE(s5kjn1_modes)) {
		scenario = MSDK_SCENARIO_ID_CAMERA_PREVIEW;
		ret = ERROR_INVALID_SCENARIO_ID;
	}

	mode = s5kjn1_get_mode(scenario);
	s5kjn1_use_mode(scenario);
	if (s5kjn1_write_table(mode->regs, mode->num_regs))
		return ERROR_SENSOR_CONNECT_FAIL;
	s5kjn1_write8(S5KJN1_REG_ORIENTATION, IMAGE_HV_MIRROR);

	return ret;
}

static u32 s5kjn1_pixel_rate(const struct s5kjn1_mode *mode)
{
	return mode->pclk / (mode->line_length - 80) * mode->crop.w2_tg_size;
}

/* Results that do not fit are written through a pointer in the second word */
static void *s5kjn1_out(const unsigned long long *para)
{
	return (void *)(uintptr_t)para[1];
}

static MUINT32 s5kjn1_feature_control(MSDK_SENSOR_FEATURE_ENUM feature,
				      MUINT8 *para, MUINT32 *para_len)
{
	MSDK_SENSOR_REG_INFO_STRUCT *reg = (void *)para;
	unsigned long long *para64 = (void *)para;
	u32 *para32 = (void *)para;
	u16 *para16 = (void *)para;
	const struct s5kjn1_mode *mode;

	switch (feature) {
	case SENSOR_FEATURE_GET_PERIOD:
		para16[0] = s5kjn1.line_length;
		para16[1] = s5kjn1.frame_length;
		*para_len = 4;
		break;
	case SENSOR_FEATURE_GET_PIXEL_CLOCK_FREQ:
		*para32 = s5kjn1.pclk;
		*para_len = 4;
		break;
	case SENSOR_FEATURE_SET_ESHUTTER:
		s5kjn1_set_shutter(*para32);
		break;
	case SENSOR_FEATURE_SET_GAIN:
		s5kjn1_set_gain(*para16);
		break;
	case SENSOR_FEATURE_SET_REGISTER:
		s5kjn1_write8(reg->RegAddr, reg->RegData);
		break;
	case SENSOR_FEATURE_GET_REGISTER:
		reg->RegData = s5kjn1_read8(reg->RegAddr);
		break;
	case SENSOR_FEATURE_GET_LENS_DRIVER_ID:
		*para32 = LENS_DRIVER_ID_DO_NOT_CARE;
		*para_len = 4;
		break;
	case SENSOR_FEATURE_SET_VIDEO_MODE:
		s5kjn1_set_video_mode(*para32);
		break;
	case SENSOR_FEATURE_CHECK_SENSOR_ID:
		s5kjn1_check_id(para32);
		break;
	case SENSOR_FEATURE_SET_AUTO_FLICKER_MODE:
		s5kjn1.autoflicker = *para;
		break;
	case SENSOR_FEATURE_SET_TEST_PATTERN:
		s5kjn1_set_test_pattern(*para);
		break;
	case SENSOR_FEATURE_GET_TEST_PATTERN_CHECKSUM_VALUE:
		*para32 = S5KJN1_CHECKSUM;
		*para_len = 4;
		break;
	case SENSOR_FEATURE_SET_FRAMERATE:
		s5kjn1.fps = *para32;
		break;
	case SENSOR_FEATURE_SET_SHUTTER_FRAME_TIME:
		s5kjn1_set_shutter_frame_length(para64[0], para64[1]);
		break;
	case SENSOR_FEATURE_SET_STREAMING_SUSPEND:
		s5kjn1_stop_streaming();
		break;
	case SENSOR_FEATURE_SET_STREAMING_RESUME:
		if (para64[0])
			s5kjn1_set_shutter(para64[0]);
		s5kjn1_write8(S5KJN1_REG_STREAMING, 1);
		break;
	case SENSOR_FEATURE_SET_MAX_FRAME_RATE_BY_SCENARIO:
		s5kjn1_set_scenario_fps(para64[0], para64[1]);
		break;
	case SENSOR_FEATURE_GET_4CELL_DATA:
		if (!para16[0])
			s5kjn1_get_4cell(s5kjn1_out(para64));
		break;
	case SENSOR_FEATURE_GET_SENSOR_SYNC_MODE_CAPACITY:
	case SENSOR_FEATURE_GET_BINNING_TYPE:
		*para32 = 1;
		*para_len = 4;
		break;
	case SENSOR_FEATURE_GET_SENSOR_SYNC_MODE:
		*para32 = s5kjn1.sync_mode;
		*para_len = 4;
		break;
	case SENSOR_FEATURE_SET_SENSOR_SYNC_MODE:
		s5kjn1.sync_mode = *para32;
		break;
	case SENSOR_FEATURE_GET_AE_EFFECTIVE_FRAME_FOR_LE:
		*para32 = 2;
		break;
	case SENSOR_FEATURE_GET_AE_FRAME_MODE_FOR_LE:
		*para32 = 0;
		break;
	case SENSOR_FEATURE_GET_GAIN_RANGE_BY_SCENARIO:
		para64[1] = S5KJN1_MIN_GAIN;
		para64[2] = S5KJN1_MAX_GAIN;
		break;
	case SENSOR_FEATURE_GET_BASE_GAIN_ISO_AND_STEP:
		para64[0] = 100;
		para64[1] = 2;
		para64[2] = 2;
		break;
	case SENSOR_FEATURE_GET_MIN_SHUTTER_BY_SCENARIO:
		para64[1] = S5KJN1_MIN_SHUTTER;
		para64[2] = para64[0] == MSDK_SCENARIO_ID_CUSTOM3 ? 1 : 2;
		break;
	case SENSOR_FEATURE_GET_FRAME_CTRL_INFO_BY_SCENARIO:
		para64[1] = 1;
		para64[2] = S5KJN1_MARGIN;
		break;
	case SENSOR_FEATURE_GET_DEFAULT_FRAME_RATE_BY_SCENARIO:
		*(u32 *)s5kjn1_out(para64) = s5kjn1_get_mode(para64[0])->max_fps;
		break;
	case SENSOR_FEATURE_GET_CROP_INFO:
		mode = s5kjn1_get_mode(para64[0]);
		memcpy(s5kjn1_out(para64), &mode->crop, sizeof(mode->crop));
		break;
	case SENSOR_FEATURE_GET_VC_INFO:
		memcpy(s5kjn1_out(para64), &s5kjn1_vc_info,
		       sizeof(s5kjn1_vc_info));
		break;
	case SENSOR_FEATURE_GET_PDAF_INFO:
		if (para64[0] <= MSDK_SCENARIO_ID_CAMERA_CAPTURE_JPEG)
			memcpy(s5kjn1_out(para64), &s5kjn1_pd_info,
			       sizeof(s5kjn1_pd_info));
		break;
	case SENSOR_FEATURE_GET_SENSOR_PDAF_CAPACITY:
		*(u32 *)s5kjn1_out(para64) =
			para64[0] <= MSDK_SCENARIO_ID_VIDEO_PREVIEW;
		break;
	case SENSOR_FEATURE_GET_MIPI_PIXEL_RATE:
		*(u32 *)s5kjn1_out(para64) =
			s5kjn1_get_mode(para64[0])->mipi_rate;
		break;
	case SENSOR_FEATURE_GET_PIXEL_RATE:
		*(u32 *)s5kjn1_out(para64) =
			s5kjn1_pixel_rate(s5kjn1_get_mode(para64[0]));
		break;
	case SENSOR_FEATURE_GET_OFFSET_TO_START_OF_EXPOSURE:
		*(u32 *)s5kjn1_out(para64) = S5KJN1_EXPOSURE_START_NS;
		break;
	case SENSOR_FEATURE_GET_PIXEL_CLOCK_FREQ_BY_SCENARIO:
		*(u32 *)s5kjn1_out(para64) = s5kjn1_get_mode(para64[0])->pclk;
		break;
	case SENSOR_FEATURE_GET_PERIOD_BY_SCENARIO:
		mode = s5kjn1_get_mode(para64[0]);
		*(u32 *)s5kjn1_out(para64) =
			(u32)mode->frame_length << 16 | mode->line_length;
		break;
	case SENSOR_FEATURE_GET_AWB_REQ_BY_SCENARIO:
		*(u32 *)s5kjn1_out(para64) =
			para64[0] == MSDK_SCENARIO_ID_CUSTOM3;
		break;
	default:
		break;
	}

	return ERROR_NONE;
}

static MUINT32 s5kjn1_close(void)
{
	return ERROR_NONE;
}

static struct SENSOR_FUNCTION_STRUCT s5kjn1_func = {
	.SensorOpen = s5kjn1_open,
	.SensorGetInfo = s5kjn1_get_info,
	.SensorGetResolution = s5kjn1_get_resolution,
	.SensorFeatureControl = s5kjn1_feature_control,
	.SensorControl = s5kjn1_control,
	.SensorClose = s5kjn1_close,
};

UINT32 S5KJN1P740_MIPI_RAW_SensorInit(struct SENSOR_FUNCTION_STRUCT **func)
{
	if (func)
		*func = &s5kjn1_func;
	return ERROR_NONE;
}
