// SPDX-License-Identifier: GPL-2.0-only
/*
 * Fast charging of the Infinix X666 with chargers that raise VBUS when asked
 * through the USB data lines, as done by its stock kernel
 *
 * The flow follows that of Pump Express in mtk_pe20_intf.c.
 */

#include <linux/delay.h>
#include <linux/device.h>
#include <linux/errno.h>
#include <linux/mutex.h>
#include <linux/of.h>

#include "mtk_charger_intf.h"
#include "mtk_charger_init.h"

/* Unit of the following values is uV, uA */
#define DPDM_TA_VBUS_ORG	5000000
#define DPDM_TA_VBUS_TOLERANCE	1000000
#define DPDM_TA_MIVR_GAP	800000
#define DPDM_TA_DETECT_CURRENT	1000000
#define DPDM_TA_LEAVE_CURRENT	1000000

struct mtk_dpdm_ta_desc {
	const char *name;
	const char *dt_prop;
	int vbus;
	unsigned int input_current;
	bool mivr_when_detected;	/* limit a voltage drop from the start */
	int (*set_vbus_high)(struct charger_device *chg_dev, bool high);
};

/* Checked in this order */
static const struct mtk_dpdm_ta_desc dpdm_ta_descs[NR_DPDM_TA] = {
	[DPDM_TA_TC30] = {
		.name = "tc30",
		.dt_prop = "enable_tc30",
		.vbus = 7500000,
		.input_current = 2400000,
		.mivr_when_detected = true,
		.set_vbus_high = charger_dev_set_tc30_7v5,
	},
	[DPDM_TA_HVDCP20] = {
		.name = "hvdcp20",
		.dt_prop = "enable_hvdcp20",
		.vbus = 9000000,
		.input_current = 2000000,
		.set_vbus_high = charger_dev_set_hvdcp_9v,
	},
};

/* USB PD sets the voltage itself, so do not ask in another way as well. */
static bool dpdm_ta_is_allowed(struct charger_manager *pinfo)
{
	return pinfo->enable_hv_charging &&
	       pinfo->pd_type != MTK_PD_CONNECT_PE_READY_SNK &&
	       pinfo->pd_type != MTK_PD_CONNECT_PE_READY_SNK_PD30 &&
	       pinfo->pd_type != MTK_PD_CONNECT_PE_READY_SNK_APDO;
}

static int dpdm_ta_get_vbus(void)
{
	return battery_get_vbus() * 1000;
}

static bool dpdm_ta_is_connect(struct mtk_dpdm_ta *ta)
{
	/* After the cable is out, is_connect stays set until the next check */
	return ta->is_connect && !ta->is_cable_out_occur;
}

static bool dpdm_ta_vbus_is(int uV)
{
	return abs(dpdm_ta_get_vbus() - uV) < DPDM_TA_VBUS_TOLERANCE;
}

static void dpdm_ta_set_mivr(struct charger_manager *pinfo, int uV)
{
	int ret = charger_dev_set_mivr(pinfo->chg1_dev, uV);

	if (ret < 0)
		chr_err("%s: failed, ret = %d\n", __func__, ret);
}

static int dpdm_ta_reset_ta_vchr(struct charger_manager *pinfo,
				 struct mtk_dpdm_ta *ta)
{
	int ret, i;

	ret = ta->desc->set_vbus_high(pinfo->chg1_dev, false);
	if (ret < 0) {
		chr_err("%s: failed, ret = %d\n", __func__, ret);
		return ret;
	}

	dpdm_ta_set_mivr(pinfo, pinfo->data.min_charger_voltage);
	for (i = 0; i < 3; i++) {
		/* The voltage needs time to fall */
		if (i > 0 && !ta->is_cable_out_occur)
			msleep(250);
		if (dpdm_ta_vbus_is(DPDM_TA_VBUS_ORG)) {
			ta->is_connect = false;
			return ret;
		}
	}

	if (ta->is_connect) {
		chr_err("%s: VBUS is still high\n", __func__);
		dpdm_ta_set_mivr(pinfo, ta->desc->vbus - DPDM_TA_MIVR_GAP);
	}
	return ret;
}

static int dpdm_ta_leave(struct charger_manager *pinfo,
			 struct mtk_dpdm_ta *ta)
{
	int ret = dpdm_ta_reset_ta_vchr(pinfo, ta);

	if (ret < 0 || ta->is_connect) {
		chr_err("%s: failed, is_connect = %d, ret = %d\n", __func__,
			ta->is_connect, ret);
		return ret;
	}
	charger_enable_vbus_ovp(pinfo, true);
	dpdm_ta_set_mivr(pinfo, pinfo->data.min_charger_voltage);
	return ret;
}

static int dpdm_ta_request(struct charger_manager *pinfo,
			   struct mtk_dpdm_ta *ta)
{
	int ret;

	if (ta->is_cable_out_occur || !dpdm_ta_is_allowed(pinfo))
		return -EIO;
	ret = ta->desc->set_vbus_high(pinfo->chg1_dev, true);
	if (ret < 0)
		return ret;
	msleep(250);
	return dpdm_ta_vbus_is(ta->desc->vbus) ? 0 : -EIO;
}

static int dpdm_ta_raise_vbus(struct charger_manager *pinfo,
			      struct mtk_dpdm_ta *ta)
{
	int ret, i;

	/* Charge slowly while the voltage changes */
	charger_dev_set_charging_current(pinfo->chg1_dev,
					 DPDM_TA_DETECT_CURRENT);
	msleep(50);

	for (i = 0; i < 2; i++) {
		ret = dpdm_ta_request(pinfo, ta);
		chr_info("%s: %s try %d, vbus = %d, ret = %d\n", __func__,
			 ta->desc->name, i, dpdm_ta_get_vbus(), ret);
		if (!ret)
			return 0;
		dpdm_ta_set_mivr(pinfo, pinfo->data.min_charger_voltage);
		if (ta->is_cable_out_occur ||
		    mt_get_charger_type() == CHARGER_UNKNOWN ||
		    !dpdm_ta_is_allowed(pinfo))
			break;
	}
	return -EIO;
}

static int dpdm_ta_detect_ta(struct charger_manager *pinfo,
			     struct mtk_dpdm_ta *ta)
{
	int ret;

	charger_enable_vbus_ovp(pinfo, false);
	ret = dpdm_ta_raise_vbus(pinfo, ta);
	ta->to_check_chr_type = false;
	if (ret < 0) {
		ta->is_connect = false;
		dpdm_ta_reset_ta_vchr(pinfo, ta);
		charger_enable_vbus_ovp(pinfo, true);
		return ret;
	}
	ta->is_connect = true;
	if (ta->desc->mivr_when_detected)
		dpdm_ta_set_mivr(pinfo, ta->desc->vbus - DPDM_TA_MIVR_GAP);
	return 0;
}

static void dpdm_ta_plugout_reset(struct charger_manager *pinfo,
				  struct mtk_dpdm_ta *ta)
{
	ta->is_connect = false;
	ta->is_cable_out_occur = false;
	ta->to_check_chr_type = true;
	ta->unexpected_leave_cnt = 0;
	charger_enable_vbus_ovp(pinfo, true);
	dpdm_ta_set_mivr(pinfo, pinfo->data.min_charger_voltage);
}

static int dpdm_ta_check_charger(struct charger_manager *pinfo,
				 struct mtk_dpdm_ta *ta)
{
	int soc, ret = 0;

	if (!ta->is_supported)
		return -ENOTSUPP;
	if (!ta->is_enabled || !dpdm_ta_is_allowed(pinfo))
		return 0;

	mutex_lock(&ta->access_lock);
	__pm_stay_awake(ta->suspend_lock);

	if (ta->is_cable_out_occur)
		dpdm_ta_plugout_reset(pinfo, ta);

	soc = battery_get_soc();
	if (!ta->to_check_chr_type ||
	    mt_get_charger_type() != STANDARD_CHARGER ||
	    soc < pinfo->data.ta_start_battery_soc ||
	    soc >= pinfo->data.ta_stop_battery_soc)
		goto out;

	ta->is_connect = false;
	ret = dpdm_ta_reset_ta_vchr(pinfo, ta);
	if (ret >= 0)
		ret = dpdm_ta_detect_ta(pinfo, ta);
	chr_info("%s: %s is_connect = %d, soc = %d, ret = %d\n", __func__,
		 ta->desc->name, ta->is_connect, soc, ret);
out:
	__pm_relax(ta->suspend_lock);
	mutex_unlock(&ta->access_lock);
	return ret;
}

static int dpdm_ta_check_leave_status(struct charger_manager *pinfo,
				      struct mtk_dpdm_ta *ta)
{
	int ichg;

	/* The charger went back to 5 V by itself, try again twice */
	if (dpdm_ta_vbus_is(DPDM_TA_VBUS_ORG)) {
		if (++ta->unexpected_leave_cnt < 3)
			ta->to_check_chr_type = true;
		return dpdm_ta_leave(pinfo, ta);
	}

	ichg = battery_get_bat_current() * 100;
	if (ichg > 0 && ichg < DPDM_TA_LEAVE_CURRENT &&
	    battery_get_soc() > pinfo->data.ta_stop_battery_soc)
		return dpdm_ta_leave(pinfo, ta);
	return 0;
}

static int dpdm_ta_start_algorithm(struct charger_manager *pinfo,
				   struct mtk_dpdm_ta *ta)
{
	int ret = 0;

	if (!ta->is_enabled)
		return 0;

	mutex_lock(&ta->access_lock);
	__pm_stay_awake(ta->suspend_lock);

	if (!dpdm_ta_is_connect(ta)) {
		ret = -EIO;
		goto out;
	}
	if (!dpdm_ta_is_allowed(pinfo)) {
		chr_info("%s: high voltage is not allowed\n", __func__);
		ta->to_check_chr_type = true;
		ret = dpdm_ta_leave(pinfo, ta);
		goto out;
	}

	ret = dpdm_ta_check_leave_status(pinfo, ta);
	if (ret < 0 || !ta->is_connect || dpdm_ta_vbus_is(ta->desc->vbus))
		goto out;

	ret = dpdm_ta_raise_vbus(pinfo, ta);
	if (ret < 0)
		dpdm_ta_leave(pinfo, ta);
	else
		dpdm_ta_set_mivr(pinfo, ta->desc->vbus - DPDM_TA_MIVR_GAP);
out:
	__pm_relax(ta->suspend_lock);
	mutex_unlock(&ta->access_lock);
	return ret;
}

static struct mtk_dpdm_ta *dpdm_ta_get_connected(struct charger_manager *pinfo)
{
	int i;

	for (i = 0; i < NR_DPDM_TA; i++)
		if (dpdm_ta_is_connect(&pinfo->dpdm_ta[i]))
			return &pinfo->dpdm_ta[i];
	return NULL;
}

bool mtk_dpdm_ta_is_connect(struct charger_manager *pinfo)
{
	return dpdm_ta_get_connected(pinfo);
}

void mtk_dpdm_ta_reset(struct charger_manager *pinfo)
{
	struct mtk_dpdm_ta *ta = dpdm_ta_get_connected(pinfo);

	if (ta)
		dpdm_ta_reset_ta_vchr(pinfo, ta);
}

void mtk_dpdm_ta_check_charger(struct charger_manager *pinfo)
{
	struct mtk_dpdm_ta *ta;
	int i;

	/*
	 * Forget the last charger before looking for a new one, because the
	 * search ends at the first kind that works.
	 */
	for (i = 0; i < NR_DPDM_TA; i++) {
		ta = &pinfo->dpdm_ta[i];
		mutex_lock(&ta->access_lock);
		if (ta->is_supported && ta->is_enabled &&
		    dpdm_ta_is_allowed(pinfo) && ta->is_cable_out_occur)
			dpdm_ta_plugout_reset(pinfo, ta);
		mutex_unlock(&ta->access_lock);
	}

	for (i = 0; i < NR_DPDM_TA; i++) {
		dpdm_ta_check_charger(pinfo, &pinfo->dpdm_ta[i]);
		if (dpdm_ta_is_connect(&pinfo->dpdm_ta[i]))
			return;
	}
}

void mtk_dpdm_ta_start_algorithm(struct charger_manager *pinfo)
{
	struct mtk_dpdm_ta *ta = dpdm_ta_get_connected(pinfo);

	if (ta)
		dpdm_ta_start_algorithm(pinfo, ta);
}

void mtk_dpdm_ta_set_charging_current(struct charger_manager *pinfo,
				      unsigned int *ichg, unsigned int *aicr)
{
	struct mtk_dpdm_ta *ta = dpdm_ta_get_connected(pinfo);

	if (!ta)
		return;
	*aicr = ta->desc->input_current;
	*ichg = pinfo->data.ta_ac_charger_current;
}

/* Some limits skip mtk_dpdm_ta_set_charging_current(), so check them again. */
void mtk_dpdm_ta_cap_current(struct charger_manager *pinfo, int *ichg,
			     int *aicr)
{
	struct mtk_dpdm_ta *ta = dpdm_ta_get_connected(pinfo);

	if (!ta)
		return;
	*aicr = min_t(int, *aicr, ta->desc->input_current);
	*ichg = min_t(int, *ichg, pinfo->data.ta_ac_charger_current);
}

void mtk_dpdm_ta_set_to_check(struct charger_manager *pinfo)
{
	int i;

	for (i = 0; i < NR_DPDM_TA; i++) {
		mutex_lock(&pinfo->dpdm_ta[i].access_lock);
		pinfo->dpdm_ta[i].to_check_chr_type = true;
		mutex_unlock(&pinfo->dpdm_ta[i].access_lock);
	}
}

void mtk_dpdm_ta_enable(struct charger_manager *pinfo)
{
	struct mtk_dpdm_ta *ta;
	int i;

	for (i = 0; i < NR_DPDM_TA; i++) {
		ta = &pinfo->dpdm_ta[i];
		mutex_lock(&ta->access_lock);
		if (!ta->is_enabled) {
			ta->is_enabled = true;
			ta->to_check_chr_type = true;
		}
		mutex_unlock(&ta->access_lock);
	}
}

void mtk_dpdm_ta_disable(struct charger_manager *pinfo)
{
	struct mtk_dpdm_ta *ta;
	int i;

	for (i = 0; i < NR_DPDM_TA; i++) {
		ta = &pinfo->dpdm_ta[i];
		mutex_lock(&ta->access_lock);
		if (ta->is_enabled && dpdm_ta_is_connect(ta))
			dpdm_ta_reset_ta_vchr(pinfo, ta);
		ta->is_enabled = false;
		mutex_unlock(&ta->access_lock);
	}
}

/* Does not take access_lock because detection holds it for seconds */
void mtk_dpdm_ta_plug_out(struct charger_manager *pinfo)
{
	int i;

	for (i = 0; i < NR_DPDM_TA; i++)
		WRITE_ONCE(pinfo->dpdm_ta[i].is_cable_out_occur, true);
}

void mtk_dpdm_ta_init(struct charger_manager *pinfo, struct device_node *np)
{
	struct mtk_dpdm_ta *ta;
	int i;

	for (i = 0; i < NR_DPDM_TA; i++) {
		ta = &pinfo->dpdm_ta[i];
		ta->desc = &dpdm_ta_descs[i];
		mutex_init(&ta->access_lock);
		ta->suspend_lock = wakeup_source_register(NULL, ta->desc->name);
		ta->is_supported = ta->suspend_lock &&
			of_property_read_bool(np, ta->desc->dt_prop);
		ta->to_check_chr_type = true;
		ta->is_enabled = true;
	}
}
