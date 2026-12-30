# SPDX-License-Identifier: GPL-2.0
#
# Drivers for the MediaTek connectivity chip inside MT6833 with the
# MT6631 radio. The Android build passes the options below to each
# directory. No other combination is supported.
#
export TARGET_BUILD_VARIANT := user
export MTK_CONSYS_ADIE := MT6631
export BT_PLATFORM := connac1x
export CFG_FM_PLAT := mt6631
export CFG_FM_CHIP := mt6631

# When built in, wmt_loader starts all drivers through /dev/wmtdetect.
subdir-ccflags-$(CONFIG_MTK_COMBO_DRV) += -DMTK_WCN_REMOVE_KERNEL_MODULE
subdir-ccflags-$(CONFIG_MTK_COMBO_DRV) += -DMTK_WCN_BUILT_IN_DRIVER

obj-$(CONFIG_MTK_COMBO_DRV) += common/
obj-$(CONFIG_MTK_COMBO_DRV) += connfem/
obj-$(CONFIG_MTK_COMBO_DRV) += wlan/adaptor/
obj-$(CONFIG_MTK_COMBO_DRV) += bt/mt66xx/wmt/
obj-$(CONFIG_MTK_COMBO_DRV) += gps/
obj-$(CONFIG_MTK_COMBO_DRV) += fmradio/
obj-$(CONFIG_MTK_COMBO_DRV) += wlan/core/gen4m/
