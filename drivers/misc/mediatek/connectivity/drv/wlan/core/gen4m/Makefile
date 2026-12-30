# SPDX-License-Identifier: GPL-2.0
#
# Wi-Fi driver for the SOC2_1X1 radio inside MT6833. The options match the
# module on the X666 vendor partition as far as its symbols and tables show.
#
MODULE_NAME := wlan_drv_gen4m
obj-$(CONFIG_MTK_COMBO_DRV) += $(MODULE_NAME).o

CONN_DIR := $(srctree)/drivers/misc/mediatek/connectivity
MTK_DIR := $(srctree)/drivers/misc/mediatek
WIFI_DIR := $(srctree)/$(src)
MTK_PLATFORM := $(subst ",,$(CONFIG_MTK_PLATFORM))

ccflags-y += -Wno-format -Wno-parentheses -Wno-unused-result -Wno-unused-value

# Chip, bus and platform
ccflags-y += -DLINUX -DSOC2_1X1 -D_HIF_AXI=1
ccflags-y += -DCFG_SUPPORT_CONNAC2X=0 -DCFG_SUPPORT_CONNAC2X_2x2=0
ccflags-y += -DCFG_SUPPORT_CONNINFRA=0 -DCFG_ANDORID_CONNINFRA_SUPPORT=0
ccflags-y += -DCFG_ANDORID_CONNINFRA_COREDUMP_SUPPORT=0
ccflags-y += -DCFG_SUPPORT_PRE_ON_PHY_ACTION=0
ccflags-y += -DCFG_ENABLE_HOST_BUS_TIMEOUT=0
ccflags-y += -DCFG_DOWNLOAD_DYN_MEMORY_MAP=0
ccflags-y += -DCFG_MTK_ANDROID_WMT=1 -DMTK_WCN_WMT_STP_EXP_SYMBOL_ABSTRACT
ccflags-y += -DCFG_MTK_ANDROID_EMI=1 -DCONFIG_WLAN_MTK_EMI=1
ccflags-y += -DWMT_IDC_SUPPORT=$(if $(CONFIG_MTK_CONN_LTE_IDC_SUPPORT),1,0)
ccflags-y += -DCFG_MTK_MDDP_SUPPORT=$(if $(CONFIG_MTK_MDDP_SUPPORT),1,0)
ccflags-y += -DCONFIG_MTK_MD_SUPPORT=1
ccflags-y += -DCONFIG_WLAN_DRV_BUILD_IN=$(if $(filter y,$(CONFIG_MTK_COMBO_DRV)),1,0)
ccflags-y += -DCFG_BUILT_IN_DRIVER=$(if $(filter y,$(CONFIG_MTK_COMBO_DRV)),1,0)

# Radio features
ccflags-y += -DCONFIG_MTK_WIFI_VHT80
ccflags-y += -DCFG_SUPPORT_802_11AX=0 -DCFG_SUPPORT_802_11BE=0
ccflags-y += -DCFG_SUPPORT_WIFI_6G=0
ccflags-y += -DCFG_SUPPORT_TWT=0 -DCFG_TWT_SMART_STA=0
ccflags-y += -DCFG_SUPPORT_POWER_THROTTLING=0
ccflags-y += -DWLAN_ENABLE_JP_CH14

# Driver features
ccflags-y += -DCFG_DRIVER_INITIAL_RUNNING_MODE=3
ccflags-y += -DCFG_SUPPORT_DUAL_STA=1
ccflags-y += -DCFG_SUPPORT_CHNL_CONFLICT_REVISE=0
ccflags-y += -DCFG_SUPPORT_NAN=0
ccflags-y += -DCFG_SUPPORT_PASSPOINT=1 -DCFG_HS20_DEBUG=1
ccflags-y += -DCFG_SUPPORT_PKT_OFLD=0
ccflags-y += -DCFG_SUPPORT_SET_IPV6_NETWORK=0
ccflags-y += -DCFG_SUPPORT_TSF_USING_BOOTTIME=1
ccflags-y += -DCFG_SUPPORT_AGPS_ASSIST=0
ccflags-y += -DCFG_TC1_FEATURE=0 -DCFG_TC3_FEATURE=0 -DCFG_TC10_FEATURE=0
ccflags-y += -DCFG_WIFI_IP_SET=1 -DCFG_WPS_DISCONNECT=1
ccflags-y += -DARP_MONITER_ENABLE=1

# Debug interfaces
ccflags-y += -DDBG=0 -DBUILD_QA_DBG=0
ccflags-y += -DWLAN_INCLUDE_PROC -DCFG_SUPPORT_DEBUG_FS=0
ccflags-y += -DCFG_SUPPORT_AEE=$(if $(CONFIG_MTK_AEE_FEATURE),1,0)
ccflags-y += -DCFG_MET_PACKET_TRACE_SUPPORT=1 -DCFG_MET_TAG_SUPPORT=0
ccflags-y += -DCONFIG_WLAN_SERVICE=1 -DCONFIG_TEST_ENGINE_OFFLOAD=1

ccflags-y += -I$(WIFI_DIR)/os -I$(WIFI_DIR)/os/linux/include
ccflags-y += -I$(WIFI_DIR)/include -I$(WIFI_DIR)/include/nic
ccflags-y += -I$(WIFI_DIR)/include/mgmt -I$(WIFI_DIR)/include/chips
ccflags-y += -I$(WIFI_DIR)/os/linux/hif/common/include
ccflags-y += -I$(WIFI_DIR)/os/linux/hif/axi/include
ccflags-y += -I$(WIFI_DIR)/wlan_service/include
ccflags-y += -I$(WIFI_DIR)/wlan_service/service/include
ccflags-y += -I$(WIFI_DIR)/wlan_service/glue/osal/include
ccflags-y += -I$(WIFI_DIR)/wlan_service/glue/hal/include
ccflags-y += -I$(CONN_DIR)/common -I$(CONN_DIR)/drv/connfem/include
ccflags-y += -I$(CONN_DIR)/drv/common/common_main/include
ccflags-y += -I$(CONN_DIR)/drv/common/common_main/linux/include
ccflags-y += -I$(MTK_DIR)/base/power/include -I$(MTK_DIR)/include/mt-plat
ccflags-y += -I$(MTK_DIR)/performance/include -I$(MTK_DIR)/pmic/include
ccflags-y += -I$(MTK_DIR)/emi/$(MTK_PLATFORM) -I$(MTK_DIR)/emi/submodule
ccflags-y += -I$(MTK_DIR)/power_throttling -I$(MTK_DIR)/mddp/include
ccflags-y += -I$(srctree)/drivers/devfreq -I$(srctree)/net

$(MODULE_NAME)-objs += common/debug.o
$(MODULE_NAME)-objs += common/dump.o
$(MODULE_NAME)-objs += common/wlan_bow.o
$(MODULE_NAME)-objs += common/wlan_he.o
$(MODULE_NAME)-objs += common/wlan_lib.o
$(MODULE_NAME)-objs += common/wlan_oid.o
$(MODULE_NAME)-objs += common/wlan_p2p.o

$(MODULE_NAME)-objs += nic/cmd_buf.o
$(MODULE_NAME)-objs += nic/nic.o
$(MODULE_NAME)-objs += nic/nic_cmd_event.o
$(MODULE_NAME)-objs += nic/nic_pwr_mgt.o
$(MODULE_NAME)-objs += nic/nic_rate.o
$(MODULE_NAME)-objs += nic/nic_rx.o
$(MODULE_NAME)-objs += nic/nic_rxd_v1.o
$(MODULE_NAME)-objs += nic/nic_tx.o
$(MODULE_NAME)-objs += nic/nic_txd_v1.o
$(MODULE_NAME)-objs += nic/nic_umac.o
$(MODULE_NAME)-objs += nic/p2p_nic.o
$(MODULE_NAME)-objs += nic/que_mgt.o

$(MODULE_NAME)-objs += os/linux/gl_ate_agent.o
$(MODULE_NAME)-objs += os/linux/gl_bow.o
$(MODULE_NAME)-objs += os/linux/gl_cfg80211.o
$(MODULE_NAME)-objs += os/linux/gl_hook_api.o
$(MODULE_NAME)-objs += os/linux/gl_init.o
$(MODULE_NAME)-objs += os/linux/gl_kal.o
$(MODULE_NAME)-objs += os/linux/gl_p2p.o
$(MODULE_NAME)-objs += os/linux/gl_p2p_cfg80211.o
$(MODULE_NAME)-objs += os/linux/gl_p2p_init.o
$(MODULE_NAME)-objs += os/linux/gl_p2p_kal.o
$(MODULE_NAME)-objs += os/linux/gl_proc.o
$(MODULE_NAME)-objs += os/linux/gl_qa_agent.o
$(MODULE_NAME)-objs += os/linux/gl_rst.o
$(MODULE_NAME)-objs += os/linux/gl_sys.o
$(MODULE_NAME)-objs += os/linux/gl_vendor.o
$(MODULE_NAME)-objs += os/linux/gl_wext.o
$(MODULE_NAME)-objs += os/linux/gl_wext_priv.o
$(MODULE_NAME)-objs += os/linux/platform.o
$(MODULE_NAME)-objs += os/linux/hif/axi/axi.o
$(MODULE_NAME)-objs += os/linux/hif/common/dbg_pdma.o
$(MODULE_NAME)-objs += os/linux/hif/common/hal_pdma.o
$(MODULE_NAME)-objs += os/linux/hif/common/kal_pdma.o
$(MODULE_NAME)-objs += os/linux/hif/common/sw_wfdma.o
$(MODULE_NAME)-objs += os/linux/plat/mt6833/plat_priv.o

$(MODULE_NAME)-objs += mgmt/aaa_fsm.o
$(MODULE_NAME)-objs += mgmt/ais_fsm.o
$(MODULE_NAME)-objs += mgmt/ap_selection.o
$(MODULE_NAME)-objs += mgmt/assoc.o
$(MODULE_NAME)-objs += mgmt/auth.o
$(MODULE_NAME)-objs += mgmt/bss.o
$(MODULE_NAME)-objs += mgmt/cnm.o
$(MODULE_NAME)-objs += mgmt/cnm_mem.o
$(MODULE_NAME)-objs += mgmt/cnm_timer.o
$(MODULE_NAME)-objs += mgmt/hem_mbox.o
$(MODULE_NAME)-objs += mgmt/hs20.o
$(MODULE_NAME)-objs += mgmt/ie_sort.o
$(MODULE_NAME)-objs += mgmt/mddp.o
$(MODULE_NAME)-objs += mgmt/mib.o
$(MODULE_NAME)-objs += mgmt/mscs.o
$(MODULE_NAME)-objs += mgmt/p2p_assoc.o
$(MODULE_NAME)-objs += mgmt/p2p_bss.o
$(MODULE_NAME)-objs += mgmt/p2p_dev_fsm.o
$(MODULE_NAME)-objs += mgmt/p2p_dev_state.o
$(MODULE_NAME)-objs += mgmt/p2p_fsm.o
$(MODULE_NAME)-objs += mgmt/p2p_func.o
$(MODULE_NAME)-objs += mgmt/p2p_ie.o
$(MODULE_NAME)-objs += mgmt/p2p_rlm.o
$(MODULE_NAME)-objs += mgmt/p2p_rlm_obss.o
$(MODULE_NAME)-objs += mgmt/p2p_role_fsm.o
$(MODULE_NAME)-objs += mgmt/p2p_role_state.o
$(MODULE_NAME)-objs += mgmt/p2p_scan.o
$(MODULE_NAME)-objs += mgmt/privacy.o
$(MODULE_NAME)-objs += mgmt/qosmap.o
$(MODULE_NAME)-objs += mgmt/rate.o
$(MODULE_NAME)-objs += mgmt/reg_rule.o
$(MODULE_NAME)-objs += mgmt/rlm.o
$(MODULE_NAME)-objs += mgmt/rlm_domain.o
$(MODULE_NAME)-objs += mgmt/rlm_obss.o
$(MODULE_NAME)-objs += mgmt/rlm_protection.o
$(MODULE_NAME)-objs += mgmt/roaming_fsm.o
$(MODULE_NAME)-objs += mgmt/rrm.o
$(MODULE_NAME)-objs += mgmt/rsn.o
$(MODULE_NAME)-objs += mgmt/saa_fsm.o
$(MODULE_NAME)-objs += mgmt/scan.o
$(MODULE_NAME)-objs += mgmt/scan_cache.o
$(MODULE_NAME)-objs += mgmt/scan_fsm.o
$(MODULE_NAME)-objs += mgmt/stats.o
$(MODULE_NAME)-objs += mgmt/swcr.o
$(MODULE_NAME)-objs += mgmt/tdls.o
$(MODULE_NAME)-objs += mgmt/thrm.o
$(MODULE_NAME)-objs += mgmt/tkip_mic.o
$(MODULE_NAME)-objs += mgmt/wapi.o
$(MODULE_NAME)-objs += mgmt/wmm.o
$(MODULE_NAME)-objs += mgmt/wnm.o

$(MODULE_NAME)-objs += chips/common/cmm_asic_connac.o
$(MODULE_NAME)-objs += chips/common/dbg_connac.o
$(MODULE_NAME)-objs += chips/common/fw_dl.o
$(MODULE_NAME)-objs += chips/soc2_1x1/soc2_1x1.o

$(MODULE_NAME)-objs += wlan_service/agent/agent.o
$(MODULE_NAME)-objs += wlan_service/service/service_test.o
$(MODULE_NAME)-objs += wlan_service/service/test_engine.o
$(MODULE_NAME)-objs += wlan_service/glue/hal/gen4m/operation_gen4m.o
$(MODULE_NAME)-objs += wlan_service/glue/osal/gen4m/net_adaption_gen4m.o
$(MODULE_NAME)-objs += wlan_service/glue/osal/gen4m/sys_adaption_gen4m.o
