/*
* Copyright (C) 2011-2014 MediaTek Inc.
*
* This program is free software: you can redistribute it and/or modify it under the terms of the
* GNU General Public License version 2 as published by the Free Software Foundation.
*
* This program is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY;
* without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
* See the GNU General Public License for more details.
*
* You should have received a copy of the GNU General Public License along with this program.
* If not, see <http://www.gnu.org/licenses/>.
*/

#ifdef DFT_TAG
#undef DFT_TAG
#endif
#define DFT_TAG         "[WMT-MOD-INIT]"

#include "wmt_detect.h"
#include "common_drv_init.h"


#if (MTK_WCN_REMOVE_KO)
int do_common_drv_init(int chip_id)
{
	int i_ret = 0;
	int i_ret_tmp = 0;

	WMT_DETECT_PR_INFO("start to do common driver init, chipid:0x%08x\n", chip_id);

	wmt_detect_set_chip_type(chip_id);

	/*
	 * MT6833 talks to the chip through BTIF. SDIO and UART are only for
	 * external chips and must not stop the other drivers. The SDIO
	 * client is always busy here, because sdio_detect_init() has
	 * registered it. WMT_init() ignores the results as well when the
	 * drivers are modules.
	 */
	i_ret_tmp = mtk_wcn_hif_sdio_drv_init();
	WMT_DETECT_PR_DBG("HIF-SDIO driver init, i_ret:%d\n", i_ret_tmp);

	/* WMT driver init */
	i_ret = mtk_wcn_common_drv_init();
	WMT_DETECT_PR_DBG("COMBO COMMON driver init, i_ret:%d\n", i_ret);

	/* STP-UART driver init */
	i_ret_tmp = mtk_wcn_stp_uart_drv_init();
	WMT_DETECT_PR_DBG("STP-UART driver init, i_ret:%d\n", i_ret_tmp);

	/* STP-SDIO driver init */
	i_ret_tmp = mtk_wcn_stp_sdio_drv_init();
	WMT_DETECT_PR_DBG("STP-SDIO driver init, i_ret:%d\n", i_ret_tmp);

	WMT_DETECT_PR_INFO("common driver init finish:%d\n", i_ret);
	return i_ret;

}
#endif

