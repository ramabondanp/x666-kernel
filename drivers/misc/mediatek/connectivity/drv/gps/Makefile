# SPDX-License-Identifier: GPL-2.0
#
# GPS driver on top of wmt_drv, with the L5 link in /dev/stpgps2.
#
MODULE_NAME := gps_drv
obj-$(CONFIG_MTK_COMBO_DRV) += $(MODULE_NAME).o

WMT_SRC_FOLDER := $(srctree)/drivers/misc/mediatek/connectivity/drv/common

ccflags-y += -DCONFIG_MTK_WCN_ARM64
ccflags-y += -DWMT_IDC_SUPPORT=$(if $(CONFIG_MTK_CONN_LTE_IDC_SUPPORT),1,0)
ccflags-y += -DMTK_WCN_WMT_STP_EXP_SYMBOL_ABSTRACT
ccflags-y += -DSOC_CO_CLOCK_FLAG=1 -DWMT_CREATE_NODE_DYNAMIC=1 -DREMOVE_MK_NODE=0
ccflags-y += -DCONFIG_GPSL5_SUPPORT -DCONFIG_GPS_CTRL_LNA_SUPPORT
ccflags-y += -I$(srctree)/drivers/misc/mediatek/include
ccflags-y += -I$(srctree)/drivers/misc/mediatek/include/mt-plat
ccflags-y += -I$(srctree)/drivers/misc/mediatek/emi/submodule
ccflags-y += -I$(srctree)/drivers/misc/mediatek/connectivity/common
ccflags-y += -I$(WMT_SRC_FOLDER)/common_main/include
ccflags-y += -I$(WMT_SRC_FOLDER)/common_main/linux/include
ccflags-y += -I$(WMT_SRC_FOLDER)/common_main/core/include
ccflags-y += -I$(WMT_SRC_FOLDER)/common_main/platform/include
ccflags-y += -I$(WMT_SRC_FOLDER)/debug_utility
ccflags-y += -I$(srctree)/$(src)/gps_stp -I$(srctree)/$(src)/gps_stp/lna_ctrl/inc

$(MODULE_NAME)-objs += gps_stp/stp_chrdev_gps.o
$(MODULE_NAME)-objs += gps_stp/stp_chrdev_gps2.o
$(MODULE_NAME)-objs += gps_stp/lna_ctrl/src/gps_lna_drv.o
$(MODULE_NAME)-$(CONFIG_MTK_GPS_EMI) += gps_stp/gps_emi.o
$(MODULE_NAME)-$(CONFIG_MTK_CONNSYS_DEDICATED_LOG_PATH) += gps_stp/fw_log_gps.o
