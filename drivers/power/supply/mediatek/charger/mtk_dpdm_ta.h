/* SPDX-License-Identifier: GPL-2.0-only */
/* Fast charging through the USB data lines, as done by the stock X666 kernel */
#ifndef __MTK_DPDM_TA_H
#define __MTK_DPDM_TA_H

struct charger_manager;
struct device_node;
struct mtk_dpdm_ta_desc;

enum mtk_dpdm_ta_type {
	DPDM_TA_TC30,
	DPDM_TA_HVDCP20,
	NR_DPDM_TA,
};

struct mtk_dpdm_ta {
	const struct mtk_dpdm_ta_desc *desc;
	struct mutex access_lock;
	struct wakeup_source *suspend_lock;
	int unexpected_leave_cnt;
	bool is_supported;
	bool to_check_chr_type;
	bool is_cable_out_occur;	/* Plug out happened while detecting */
	bool is_connect;
	bool is_enabled;
};

#ifdef CONFIG_MTK_DPDM_TA_SUPPORT
bool mtk_dpdm_ta_is_connect(struct charger_manager *pinfo);
void mtk_dpdm_ta_reset(struct charger_manager *pinfo);
void mtk_dpdm_ta_check_charger(struct charger_manager *pinfo);
void mtk_dpdm_ta_start_algorithm(struct charger_manager *pinfo);
void mtk_dpdm_ta_set_charging_current(struct charger_manager *pinfo,
				      unsigned int *ichg, unsigned int *aicr);
void mtk_dpdm_ta_cap_current(struct charger_manager *pinfo, int *ichg,
			     int *aicr);
void mtk_dpdm_ta_set_to_check(struct charger_manager *pinfo);
void mtk_dpdm_ta_enable(struct charger_manager *pinfo);
void mtk_dpdm_ta_disable(struct charger_manager *pinfo);
void mtk_dpdm_ta_plug_out(struct charger_manager *pinfo);
void mtk_dpdm_ta_init(struct charger_manager *pinfo, struct device_node *np);
#else
static inline bool mtk_dpdm_ta_is_connect(struct charger_manager *pinfo)
{
	return false;
}

static inline void mtk_dpdm_ta_reset(struct charger_manager *pinfo)
{
}

static inline void mtk_dpdm_ta_check_charger(struct charger_manager *pinfo)
{
}

static inline void mtk_dpdm_ta_start_algorithm(struct charger_manager *pinfo)
{
}

static inline void mtk_dpdm_ta_set_charging_current(struct charger_manager *pinfo,
				      unsigned int *ichg, unsigned int *aicr)
{
}

static inline void mtk_dpdm_ta_cap_current(struct charger_manager *pinfo,
					   int *ichg, int *aicr)
{
}

static inline void mtk_dpdm_ta_set_to_check(struct charger_manager *pinfo)
{
}

static inline void mtk_dpdm_ta_enable(struct charger_manager *pinfo)
{
}

static inline void mtk_dpdm_ta_disable(struct charger_manager *pinfo)
{
}

static inline void mtk_dpdm_ta_plug_out(struct charger_manager *pinfo)
{
}

static inline void mtk_dpdm_ta_init(struct charger_manager *pinfo, struct device_node *np)
{
}
#endif /* CONFIG_MTK_DPDM_TA_SUPPORT */

#endif /* __MTK_DPDM_TA_H */
