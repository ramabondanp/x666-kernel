/* SPDX-License-Identifier: GPL-2.0 */
#ifndef _GC08A3_OTP_H
#define _GC08A3_OTP_H

struct i2c_client;

unsigned int gc08a3_read_region(struct i2c_client *client, unsigned int addr,
				unsigned char *data, unsigned int size);

#endif /* _GC08A3_OTP_H */
