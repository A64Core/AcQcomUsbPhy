/*
 * Copyright (c) 2026, A64Core Contributors. All rights reserved.
 * Based on Linux drivers/phy/qualcomm/phy-qcom-qmp-combo.c, phy-qcom-qmp-usb.c,
 * phy-qcom-snps-femto-v2.c, and drivers/clk/qcom/gcc-sc8280xp.c:
 *   Copyright (c) 2017-2020, The Linux Foundation. All rights reserved.
 *   Copyright (c) 2024-2026, Qualcomm Innovation Center, Inc. All rights reserved.
 * SPDX-License-Identifier: GPL-2.0-only
 */

#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOService.h>

// MMIO offsets relative to 16KB-aligned PHY window base 0x088E4000 (size 0x24000)
static constexpr uint32_t kUsb0HsPhyOff   = 0x00001000u; // 0x088E5000 (0x400)
static constexpr uint32_t kUsb2HsPhy0Off  = 0x00003000u; // 0x088E7000 (0x400)
static constexpr uint32_t kUsb2HsPhy1Off  = 0x00004000u; // 0x088E8000 (0x400)
static constexpr uint32_t kUsb2HsPhy2Off  = 0x00005000u; // 0x088E9000 (0x400)
static constexpr uint32_t kUsb2HsPhy3Off  = 0x00006000u; // 0x088EA000 (0x400)
static constexpr uint32_t kUsb0QmpPhyOff  = 0x00007000u; // 0x088EB000 (0x4000)
static constexpr uint32_t kUsb2QmpPhy0Off = 0x0000B000u; // 0x088EF000 (0x2000)
static constexpr uint32_t kUsb2QmpPhy1Off = 0x0000D000u; // 0x088F1000 (0x2000)
static constexpr uint32_t kUsb1HsPhyOff   = 0x0001E000u; // 0x08902000 (0x400)
static constexpr uint32_t kUsb1QmpPhyOff  = 0x0001F000u; // 0x08903000 (0x4000)
static constexpr uint32_t kMinPhyWinLen   = 0x00023000u;

// SC8280XP GCC BCR reset registers (Linux drivers/clk/qcom/gcc-sc8280xp.c)
static constexpr uint32_t kBcrQusb2Prim      = 0x00012000u;
static constexpr uint32_t kBcrQusb2Sec       = 0x00012004u;
static constexpr uint32_t kBcrQusb2Hs0Mp     = 0x00012008u;
static constexpr uint32_t kBcrQusb2Hs1Mp     = 0x0001200Cu;
static constexpr uint32_t kBcrQusb2Hs2Mp     = 0x00012010u;
static constexpr uint32_t kBcrQusb2Hs3Mp     = 0x00012014u;
static constexpr uint32_t kBcrUsb3PhyPrim    = 0x00050000u;
static constexpr uint32_t kBcrUsb4DpPhyPrim  = 0x0004A008u;
static constexpr uint32_t kBcrUsb3PhySec     = 0x0005000Cu;
static constexpr uint32_t kBcrUsb41DpPhyPrim = 0x000B9020u;
static constexpr uint32_t kBcrUsb3UniMp0     = 0x00050018u;
static constexpr uint32_t kBcrUsb3UniMp1     = 0x0005001Cu;
static constexpr uint32_t kBcrUsb3UniPhyMp0  = 0x00050020u;
static constexpr uint32_t kBcrUsb3UniPhyMp1  = 0x00050024u;

// QMP v5 USB3 Uni-PHY sub-block offsets (Linux phy-qcom-qmp-usb.c qmp_usb_offsets_v5)
static constexpr uint32_t kUniSerdesOff = 0x0000u;
static constexpr uint32_t kUniPcsOff    = 0x0200u;
static constexpr uint32_t kUniTxOff     = 0x0E00u;
static constexpr uint32_t kUniRxOff     = 0x1000u;
static constexpr uint32_t kUniPcsUsbOff = 0x1200u;

// Synopsys 5nm USB2 HS PHY registers (Linux drivers/phy/qualcomm/phy-qcom-snps-femto-v2.c)
static constexpr uint32_t kHsUtmiCtrl0   = 0x3Cu;
static constexpr uint32_t kHsUtmiCtrl5   = 0x50u;
static constexpr uint32_t kHsCtrlCommon0 = 0x54u;
static constexpr uint32_t kHsCtrlCommon1 = 0x58u;
static constexpr uint32_t kHsCtrlCommon2 = 0x5Cu;
static constexpr uint32_t kHsCtrl1       = 0x60u;
static constexpr uint32_t kHsCtrl2       = 0x64u;
static constexpr uint32_t kHsCfg0        = 0x94u;
static constexpr uint32_t kHsRefclkCtrl  = 0xA0u;

// QMP v5 5nm USB43DP Combo PHY sub-block offsets (Linux qmp_combo_offsets_v5)
static constexpr uint32_t kQmpComOff    = 0x0000u;
static constexpr uint32_t kQmpTxaOff    = 0x0400u;
static constexpr uint32_t kQmpRxaOff    = 0x0600u;
static constexpr uint32_t kQmpTxbOff    = 0x0A00u;
static constexpr uint32_t kQmpRxbOff    = 0x0C00u;
static constexpr uint32_t kQmpSerdesOff = 0x1000u;
static constexpr uint32_t kQmpPcsOff    = 0x1400u;
static constexpr uint32_t kQmpPcsUsbOff = 0x1700u;

// DP COM v3 registers (phy-qcom-qmp-dp-com-v3.h)
static constexpr uint32_t kDpComPhyModeCtrl = 0x00u;
static constexpr uint32_t kDpComSwReset     = 0x04u;
static constexpr uint32_t kDpComPwrDnCtrl   = 0x08u;
static constexpr uint32_t kDpComSwiCtrl     = 0x0Cu;
static constexpr uint32_t kDpComTypecCtrl   = 0x10u;
static constexpr uint32_t kDpComResetOvrd   = 0x1Cu;

static constexpr uint32_t kModeUsb3        = (1u << 0);
static constexpr uint32_t kModeDp          = (1u << 1);
static constexpr uint32_t kTypecPortSelVal = (1u << 0);
static constexpr uint32_t kTypecPortSelMux = (1u << 1);

static constexpr uint32_t kSwDpReset      = (1u << 0);
static constexpr uint32_t kSwDpResetMux   = (1u << 1);
static constexpr uint32_t kSwUsb3Reset    = (1u << 2);
static constexpr uint32_t kSwUsb3ResetMux = (1u << 3);
static constexpr uint32_t kSwUsb4Reset    = (1u << 4);
static constexpr uint32_t kSwUsb4ResetMux = (1u << 5);

// QMP v5 PCS registers (phy-qcom-qmp-pcs-v5.h & phy-qcom-qmp.h)
static constexpr uint32_t kPcsSwReset      = 0x000u;
static constexpr uint32_t kPcsStatus1      = 0x014u;
static constexpr uint32_t kPcsPwrDnCtrl    = 0x040u;
static constexpr uint32_t kPcsStartCtrl    = 0x044u;
static constexpr uint32_t kPcsPhyStatusBit = (1u << 6);

// Shared orientation / mux enums with Type-C EC provider
static constexpr uint32_t kUsbcCcxReverse = 1u;
static constexpr uint32_t kUsbcCcxNone    = 2u;

static constexpr uint32_t kUsbcMuxNone  = 0u;
static constexpr uint32_t kUsbcMuxUsb2L = 1u;
static constexpr uint32_t kUsbcMuxDp4L  = 2u;
static constexpr uint32_t kUsbcMuxUsbDp = 3u;

enum QmpMode : uint32_t {
  kQmpModeUsb3Only = 0u,
  kQmpModeUsb3Dp   = 1u,
  kQmpModeDpOnly   = 2u,
};

struct QmpRegInit {
  uint16_t off;
  uint8_t  val;
};

// SC8280XP QMP v5 5nm USB43DP PHY init tables (Linux phy-qcom-qmp-combo.c)
static const QmpRegInit kSc8280xpSerdesTbl[] = {
  {0x010u, 0x01u}, // QSERDES_V5_COM_SSC_EN_CENTER
  {0x01Cu, 0x31u}, // QSERDES_V5_COM_SSC_PER1
  {0x020u, 0x01u}, // QSERDES_V5_COM_SSC_PER2
  {0x024u, 0xFDu}, // QSERDES_V5_COM_SSC_STEP_SIZE1_MODE0
  {0x028u, 0x0Du}, // QSERDES_V5_COM_SSC_STEP_SIZE2_MODE0
  {0x030u, 0xFDu}, // QSERDES_V5_COM_SSC_STEP_SIZE1_MODE1
  {0x034u, 0x0Du}, // QSERDES_V5_COM_SSC_STEP_SIZE2_MODE1
  {0x050u, 0x0Au}, // QSERDES_V5_COM_SYSCLK_BUF_ENABLE
  {0x074u, 0x02u}, // QSERDES_V5_COM_CP_CTRL_MODE0
  {0x078u, 0x02u}, // QSERDES_V5_COM_CP_CTRL_MODE1
  {0x07Cu, 0x16u}, // QSERDES_V5_COM_PLL_RCTRL_MODE0
  {0x080u, 0x16u}, // QSERDES_V5_COM_PLL_RCTRL_MODE1
  {0x084u, 0x36u}, // QSERDES_V5_COM_PLL_CCTRL_MODE0
  {0x088u, 0x36u}, // QSERDES_V5_COM_PLL_CCTRL_MODE1
  {0x094u, 0x1Au}, // QSERDES_V5_COM_SYSCLK_EN_SEL
  {0x0A4u, 0x04u}, // QSERDES_V5_COM_LOCK_CMP_EN
  {0x0ACu, 0x14u}, // QSERDES_V5_COM_LOCK_CMP1_MODE0
  {0x0B0u, 0x34u}, // QSERDES_V5_COM_LOCK_CMP2_MODE0
  {0x0B4u, 0x34u}, // QSERDES_V5_COM_LOCK_CMP1_MODE1
  {0x0B8u, 0x82u}, // QSERDES_V5_COM_LOCK_CMP2_MODE1
  {0x0BCu, 0x04u}, // QSERDES_V5_COM_DEC_START_MODE0
  {0x0C0u, 0x01u}, // QSERDES_V5_COM_DEC_START_MSB_MODE0
  {0x0C4u, 0x04u}, // QSERDES_V5_COM_DEC_START_MODE1
  {0x0C8u, 0x01u}, // QSERDES_V5_COM_DEC_START_MSB_MODE1
  {0x0CCu, 0x55u}, // QSERDES_V5_COM_DIV_FRAC_START1_MODE0
  {0x0D0u, 0xD5u}, // QSERDES_V5_COM_DIV_FRAC_START2_MODE0
  {0x0D4u, 0x05u}, // QSERDES_V5_COM_DIV_FRAC_START3_MODE0
  {0x0D8u, 0x55u}, // QSERDES_V5_COM_DIV_FRAC_START1_MODE1
  {0x0DCu, 0xD5u}, // QSERDES_V5_COM_DIV_FRAC_START2_MODE1
  {0x0E0u, 0x05u}, // QSERDES_V5_COM_DIV_FRAC_START3_MODE1
  {0x10Cu, 0x02u}, // QSERDES_V5_COM_VCO_TUNE_MAP
  {0x110u, 0xD4u}, // QSERDES_V5_COM_VCO_TUNE1_MODE0
  {0x114u, 0x00u}, // QSERDES_V5_COM_VCO_TUNE2_MODE0
  {0x118u, 0xD4u}, // QSERDES_V5_COM_VCO_TUNE1_MODE1
  {0x11Cu, 0x00u}, // QSERDES_V5_COM_VCO_TUNE2_MODE1
  {0x158u, 0x13u}, // QSERDES_V5_COM_HSCLK_SEL
  {0x15Cu, 0x00u}, // QSERDES_V5_COM_HSCLK_HS_SWITCH_SEL
  {0x168u, 0x0Au}, // QSERDES_V5_COM_CORECLK_DIV_MODE0
  {0x16Cu, 0x04u}, // QSERDES_V5_COM_CORECLK_DIV_MODE1
  {0x174u, 0x60u}, // QSERDES_V5_COM_CORE_CLK_EN
  {0x17Cu, 0x76u}, // QSERDES_V5_COM_CMN_CONFIG
  {0x058u, 0xFFu}, // QSERDES_V5_COM_PLL_IVCO
  {0x0ECu, 0x20u}, // QSERDES_V5_COM_INTEGLOOP_GAIN0_MODE0
  {0x0F4u, 0x20u}, // QSERDES_V5_COM_INTEGLOOP_GAIN0_MODE1
  {0x124u, 0x00u}, // QSERDES_V5_COM_VCO_TUNE_INITVAL2
  {0x134u, 0x01u}, // QSERDES_V5_COM_VCO_TUNE_MAXVAL2
  {0x184u, 0x0Au}, // QSERDES_V5_COM_SVS_MODE_CLK_SEL
};

static const QmpRegInit kSc8280xpTxTbl[] = {
  {0x078u, 0x05u}, // QSERDES_V5_5NM_TX_LANE_MODE_1
  {0x07Cu, 0xC2u}, // QSERDES_V5_5NM_TX_LANE_MODE_2
  {0x080u, 0x10u}, // QSERDES_V5_5NM_TX_LANE_MODE_3
  {0x030u, 0x1Fu}, // QSERDES_V5_5NM_TX_RES_CODE_LANE_OFFSET_TX
  {0x034u, 0x0Au}, // QSERDES_V5_5NM_TX_RES_CODE_LANE_OFFSET_RX
};

static const QmpRegInit kSc8280xpRxTbl[] = {
  {0x1ECu, 0x04u}, // QSERDES_V5_5NM_RX_SIGDET_CNTRL
  {0x1F4u, 0x0Eu}, // QSERDES_V5_5NM_RX_SIGDET_DEGLITCH_CNTRL
  {0x1E8u, 0x00u}, // QSERDES_V5_5NM_RX_SIGDET_ENABLES
  {0x228u, 0xD2u}, // QSERDES_V5_5NM_RX_RX_MODE_RATE_0_1_B0
  {0x22Cu, 0xD2u}, // QSERDES_V5_5NM_RX_RX_MODE_RATE_0_1_B1
  {0x230u, 0xDBu}, // QSERDES_V5_5NM_RX_RX_MODE_RATE_0_1_B2
  {0x234u, 0x21u}, // QSERDES_V5_5NM_RX_RX_MODE_RATE_0_1_B3
  {0x238u, 0x3Fu}, // QSERDES_V5_5NM_RX_RX_MODE_RATE_0_1_B4
  {0x23Cu, 0x80u}, // QSERDES_V5_5NM_RX_RX_MODE_RATE_0_1_B5
  {0x240u, 0x45u}, // QSERDES_V5_5NM_RX_RX_MODE_RATE_0_1_B6
  {0x244u, 0x00u}, // QSERDES_V5_5NM_RX_RX_MODE_RATE_0_1_B7
  {0x248u, 0x6Bu}, // QSERDES_V5_5NM_RX_RX_MODE_RATE2_B0
  {0x24Cu, 0x63u}, // QSERDES_V5_5NM_RX_RX_MODE_RATE2_B1
  {0x250u, 0xB6u}, // QSERDES_V5_5NM_RX_RX_MODE_RATE2_B2
  {0x254u, 0x23u}, // QSERDES_V5_5NM_RX_RX_MODE_RATE2_B3
  {0x258u, 0x35u}, // QSERDES_V5_5NM_RX_RX_MODE_RATE2_B4
  {0x25Cu, 0x30u}, // QSERDES_V5_5NM_RX_RX_MODE_RATE2_B5
  {0x260u, 0x8Eu}, // QSERDES_V5_5NM_RX_RX_MODE_RATE2_B6
  {0x264u, 0x00u}, // QSERDES_V5_5NM_RX_RX_MODE_RATE2_B7
  {0x130u, 0x00u}, // QSERDES_V5_5NM_RX_RX_IVCM_CAL_CODE_OVERRIDE
  {0x138u, 0x80u}, // QSERDES_V5_5NM_RX_RX_IVCM_CAL_CTRL2
  {0x140u, 0x1Bu}, // QSERDES_V5_5NM_RX_RX_SUMMER_CAL_SPD_MODE
  {0x294u, 0x38u}, // QSERDES_V5_5NM_RX_DFE_CTLE_POST_CAL_OFFSET
  {0x0BCu, 0x15u}, // QSERDES_V5_5NM_RX_UCDR_PI_CONTROLS
  {0x088u, 0x0Au}, // QSERDES_V5_5NM_RX_UCDR_SB2_GAIN2_RATE2
  {0x13Cu, 0x7Cu}, // QSERDES_V5_5NM_RX_RX_IVCM_POSTCAL_OFFSET
  {0x198u, 0x00u}, // QSERDES_V5_5NM_RX_VGA_CAL_CNTRL1
  {0x1A0u, 0x0Du}, // QSERDES_V5_5NM_RX_VGA_CAL_MAN_VAL
  {0x178u, 0x00u}, // QSERDES_V5_5NM_RX_DFE_DAC_ENABLE1
  {0x154u, 0x45u}, // QSERDES_V5_5NM_RX_DFE_3
  {0x1BCu, 0x09u}, // QSERDES_V5_5NM_RX_GM_CAL
  {0x0A4u, 0x09u}, // QSERDES_V5_5NM_RX_UCDR_FO_GAIN_RATE2
  {0x0B4u, 0x05u}, // QSERDES_V5_5NM_RX_UCDR_SO_GAIN_RATE2
  {0x310u, 0x3Fu}, // QSERDES_V5_5NM_RX_Q_PI_INTRINSIC_BIAS_RATE32
};

static const QmpRegInit kSc8280xpPcsTbl[] = {
  {0x190u, 0xE7u}, // QPHY_V5_PCS_RCVR_DTCT_DLY_P1U2_L
  {0x194u, 0x03u}, // QPHY_V5_PCS_RCVR_DTCT_DLY_P1U2_H
  {0x0C4u, 0xD0u}, // QPHY_V5_PCS_LOCK_DETECT_CONFIG1
  {0x0C8u, 0x07u}, // QPHY_V5_PCS_LOCK_DETECT_CONFIG2
  {0x0CCu, 0x20u}, // QPHY_V5_PCS_LOCK_DETECT_CONFIG3
  {0x0D8u, 0x13u}, // QPHY_V5_PCS_LOCK_DETECT_CONFIG6
  {0x0DCu, 0x21u}, // QPHY_V5_PCS_REFGEN_REQ_CONFIG1
  {0x188u, 0xAAu}, // QPHY_V5_PCS_RX_SIGDET_LVL
  {0x1B0u, 0x0Au}, // QPHY_V5_PCS_RX_CONFIG
  {0x1C0u, 0x88u}, // QPHY_V5_PCS_ALIGN_DETECT_CONFIG1
  {0x1C4u, 0x13u}, // QPHY_V5_PCS_ALIGN_DETECT_CONFIG2
  {0x1D0u, 0x0Cu}, // QPHY_V5_PCS_PCS_TX_RX_CONFIG
  {0x1DCu, 0x4Bu}, // QPHY_V5_PCS_EQ_CONFIG1
  {0x1ECu, 0x10u}, // QPHY_V5_PCS_EQ_CONFIG5
};

static const QmpRegInit kSc8280xpPcsUsbTbl[] = {
  {0x018u, 0xF8u}, // QPHY_V5_PCS_USB3_LFPS_DET_HIGH_COUNT_VAL
  {0x03Cu, 0x07u}, // QPHY_V5_PCS_USB3_RXEQTRAINING_DFE_TIME_S2
};

// SC8280XP QMP v5 USB3 Uni-PHY init tables for usb_2_qmpphy0..1 (Linux phy-qcom-qmp-usb.c)
static const QmpRegInit kSc8280xpUniSerdesTbl[] = {
  {0x094u, 0x1Au}, // QSERDES_V5_COM_SYSCLK_EN_SEL
  {0x1BCu, 0x11u}, // QSERDES_V5_COM_BIN_VCOCAL_HSCLK_SEL
  {0x158u, 0x01u}, // QSERDES_V5_COM_HSCLK_SEL
  {0x0BCu, 0x82u}, // QSERDES_V5_COM_DEC_START_MODE0
  {0x0CCu, 0xABu}, // QSERDES_V5_COM_DIV_FRAC_START1_MODE0
  {0x0D0u, 0xEAu}, // QSERDES_V5_COM_DIV_FRAC_START2_MODE0
  {0x0D4u, 0x02u}, // QSERDES_V5_COM_DIV_FRAC_START3_MODE0
  {0x1ACu, 0xCAu}, // QSERDES_V5_COM_BIN_VCOCAL_CMP_CODE1_MODE0
  {0x1B0u, 0x1Eu}, // QSERDES_V5_COM_BIN_VCOCAL_CMP_CODE2_MODE0
  {0x074u, 0x06u}, // QSERDES_V5_COM_CP_CTRL_MODE0
  {0x07Cu, 0x16u}, // QSERDES_V5_COM_PLL_RCTRL_MODE0
  {0x084u, 0x36u}, // QSERDES_V5_COM_PLL_CCTRL_MODE0
  {0x110u, 0x24u}, // QSERDES_V5_COM_VCO_TUNE1_MODE0
  {0x0B0u, 0x34u}, // QSERDES_V5_COM_LOCK_CMP2_MODE0
  {0x0ACu, 0x14u}, // QSERDES_V5_COM_LOCK_CMP1_MODE0
  {0x0A4u, 0x04u}, // QSERDES_V5_COM_LOCK_CMP_EN
  {0x050u, 0x0Au}, // QSERDES_V5_COM_SYSCLK_BUF_ENABLE
  {0x11Cu, 0x02u}, // QSERDES_V5_COM_VCO_TUNE2_MODE1
  {0x118u, 0x24u}, // QSERDES_V5_COM_VCO_TUNE1_MODE1
  {0x16Cu, 0x08u}, // QSERDES_V5_COM_CORECLK_DIV_MODE1
  {0x0C4u, 0x82u}, // QSERDES_V5_COM_DEC_START_MODE1
  {0x0D8u, 0xABu}, // QSERDES_V5_COM_DIV_FRAC_START1_MODE1
  {0x0DCu, 0xEAu}, // QSERDES_V5_COM_DIV_FRAC_START2_MODE1
  {0x0E0u, 0x02u}, // QSERDES_V5_COM_DIV_FRAC_START3_MODE1
  {0x0B8u, 0x82u}, // QSERDES_V5_COM_LOCK_CMP2_MODE1
  {0x0B4u, 0x34u}, // QSERDES_V5_COM_LOCK_CMP1_MODE1
  {0x078u, 0x06u}, // QSERDES_V5_COM_CP_CTRL_MODE1
  {0x080u, 0x16u}, // QSERDES_V5_COM_PLL_RCTRL_MODE1
  {0x088u, 0x36u}, // QSERDES_V5_COM_PLL_CCTRL_MODE1
  {0x1B4u, 0xCAu}, // QSERDES_V5_COM_BIN_VCOCAL_CMP_CODE1_MODE1
  {0x1B8u, 0x1Eu}, // QSERDES_V5_COM_BIN_VCOCAL_CMP_CODE2_MODE1
  {0x010u, 0x01u}, // QSERDES_V5_COM_SSC_EN_CENTER
  {0x01Cu, 0x31u}, // QSERDES_V5_COM_SSC_PER1
  {0x020u, 0x01u}, // QSERDES_V5_COM_SSC_PER2
  {0x030u, 0xDEu}, // QSERDES_V5_COM_SSC_STEP_SIZE1_MODE1
  {0x034u, 0x07u}, // QSERDES_V5_COM_SSC_STEP_SIZE2_MODE1
  {0x024u, 0xDEu}, // QSERDES_V5_COM_SSC_STEP_SIZE1_MODE0
  {0x028u, 0x07u}, // QSERDES_V5_COM_SSC_STEP_SIZE2_MODE0
  {0x10Cu, 0x02u}, // QSERDES_V5_COM_VCO_TUNE_MAP
};

static const QmpRegInit kSc8280xpUniTxTbl[] = {
  {0x084u, 0xA5u}, // QSERDES_V5_TX_LANE_MODE_1
  {0x088u, 0x82u}, // QSERDES_V5_TX_LANE_MODE_2
  {0x08Cu, 0x3Fu}, // QSERDES_V5_TX_LANE_MODE_3
  {0x090u, 0x3Fu}, // QSERDES_V5_TX_LANE_MODE_4
  {0x0E4u, 0x21u}, // QSERDES_V5_TX_PI_QEC_CTRL
  {0x03Cu, 0x10u}, // QSERDES_V5_TX_RES_CODE_LANE_OFFSET_TX
  {0x040u, 0x0Eu}, // QSERDES_V5_TX_RES_CODE_LANE_OFFSET_RX
};

static const QmpRegInit kSc8280xpUniRxTbl[] = {
  {0x16Cu, 0xDCu}, // QSERDES_V5_RX_RX_MODE_00_HIGH4
  {0x168u, 0xBDu}, // QSERDES_V5_RX_RX_MODE_00_HIGH3
  {0x164u, 0xFFu}, // QSERDES_V5_RX_RX_MODE_00_HIGH2
  {0x160u, 0x7Fu}, // QSERDES_V5_RX_RX_MODE_00_HIGH
  {0x15Cu, 0xFFu}, // QSERDES_V5_RX_RX_MODE_00_LOW
  {0x180u, 0xA9u}, // QSERDES_V5_RX_RX_MODE_01_HIGH4
  {0x17Cu, 0x7Bu}, // QSERDES_V5_RX_RX_MODE_01_HIGH3
  {0x178u, 0xE4u}, // QSERDES_V5_RX_RX_MODE_01_HIGH2
  {0x174u, 0x24u}, // QSERDES_V5_RX_RX_MODE_01_HIGH
  {0x170u, 0x64u}, // QSERDES_V5_RX_RX_MODE_01_LOW
  {0x044u, 0x99u}, // QSERDES_V5_RX_UCDR_PI_CONTROLS
  {0x04Cu, 0x08u}, // QSERDES_V5_RX_UCDR_SB2_THRESH1
  {0x050u, 0x08u}, // QSERDES_V5_RX_UCDR_SB2_THRESH2
  {0x054u, 0x00u}, // QSERDES_V5_RX_UCDR_SB2_GAIN1
  {0x058u, 0x04u}, // QSERDES_V5_RX_UCDR_SB2_GAIN2
  {0x030u, 0x2Fu}, // QSERDES_V5_RX_UCDR_FASTLOCK_FO_GAIN
  {0x03Cu, 0xFFu}, // QSERDES_V5_RX_UCDR_FASTLOCK_COUNT_LOW
  {0x040u, 0x0Fu}, // QSERDES_V5_RX_UCDR_FASTLOCK_COUNT_HIGH
  {0x008u, 0x0Au}, // QSERDES_V5_RX_UCDR_FO_GAIN
  {0x0D4u, 0x54u}, // QSERDES_V5_RX_VGA_CAL_CNTRL1
  {0x0D8u, 0x0Fu}, // QSERDES_V5_RX_VGA_CAL_CNTRL2
  {0x0ECu, 0x0Fu}, // QSERDES_V5_RX_RX_EQU_ADAPTOR_CNTRL2
  {0x0F4u, 0x0Au}, // QSERDES_V5_RX_RX_EQU_ADAPTOR_CNTRL4
  {0x110u, 0x47u}, // QSERDES_V5_RX_RX_EQ_OFFSET_ADAPTOR_CNTRL1
  {0x114u, 0x80u}, // QSERDES_V5_RX_RX_OFFSET_ADAPTOR_CNTRL2
  {0x11Cu, 0x04u}, // QSERDES_V5_RX_SIGDET_CNTRL
  {0x124u, 0x0Eu}, // QSERDES_V5_RX_SIGDET_DEGLITCH_CNTRL
  {0x1A4u, 0x38u}, // QSERDES_V5_RX_DFE_CTLE_POST_CAL_OFFSET
  {0x014u, 0x05u}, // QSERDES_V5_RX_UCDR_SO_GAIN
  {0x0DCu, 0x00u}, // QSERDES_V5_RX_GM_CAL
  {0x118u, 0x00u}, // QSERDES_V5_RX_SIGDET_ENABLES
};

static const QmpRegInit kSc8280xpUniPcsTbl[] = {
  {0x0C4u, 0xD0u}, // QPHY_V5_PCS_LOCK_DETECT_CONFIG1
  {0x0C8u, 0x07u}, // QPHY_V5_PCS_LOCK_DETECT_CONFIG2
  {0x0CCu, 0x20u}, // QPHY_V5_PCS_LOCK_DETECT_CONFIG3
  {0x0D8u, 0x13u}, // QPHY_V5_PCS_LOCK_DETECT_CONFIG6
  {0x190u, 0xE7u}, // QPHY_V5_PCS_RCVR_DTCT_DLY_P1U2_L
  {0x194u, 0x03u}, // QPHY_V5_PCS_RCVR_DTCT_DLY_P1U2_H
  {0x188u, 0xAAu}, // QPHY_V5_PCS_RX_SIGDET_LVL
  {0x1D0u, 0x0Cu}, // QPHY_V5_PCS_PCS_TX_RX_CONFIG
  {0x1B0u, 0x0Au}, // QPHY_V5_PCS_CDR_RESET_TIME
  {0x1C0u, 0x88u}, // QPHY_V5_PCS_ALIGN_DETECT_CONFIG1
  {0x1C4u, 0x13u}, // QPHY_V5_PCS_ALIGN_DETECT_CONFIG2
  {0x1DCu, 0x4Bu}, // QPHY_V5_PCS_EQ_CONFIG1
  {0x1ECu, 0x10u}, // QPHY_V5_PCS_EQ_CONFIG5
  {0x0DCu, 0x21u}, // QPHY_V5_PCS_REFGEN_REQ_CONFIG1
};

static const QmpRegInit kSc8280xpUniPcsUsbTbl[] = {
  {0x03Cu, 0x07u}, // QPHY_V5_PCS_USB3_RXEQTRAINING_DFE_TIME_S2
  {0x018u, 0xF8u}, // QPHY_V5_PCS_USB3_LFPS_DET_HIGH_COUNT_VAL
};

struct MpHsPhyCfg {
  uint32_t off;
  uint32_t bcr;
};

static const MpHsPhyCfg kUsb2HsCfgs[4] = {
  {kUsb2HsPhy0Off, kBcrQusb2Hs0Mp},
  {kUsb2HsPhy1Off, kBcrQusb2Hs1Mp},
  {kUsb2HsPhy2Off, kBcrQusb2Hs2Mp},
  {kUsb2HsPhy3Off, kBcrQusb2Hs3Mp},
};

struct MpUniPhyCfg {
  uint32_t off;
  uint32_t phyBcr;
  uint32_t phyPhyBcr;
};

static const MpUniPhyCfg kUsb2UniCfgs[2] = {
  {kUsb2QmpPhy0Off, kBcrUsb3UniMp0, kBcrUsb3UniPhyMp0},
  {kUsb2QmpPhy1Off, kBcrUsb3UniMp1, kBcrUsb3UniPhyMp1},
};

struct PortPhyCfg {
  uint32_t hsOff;
  uint32_t qmpOff;
  uint32_t hsBcr;
  uint32_t qmpPhyBcr;
  uint32_t qmpComBcr;
};

static const PortPhyCfg kPortCfgs[2] = {
  {kUsb0HsPhyOff, kUsb0QmpPhyOff, kBcrQusb2Prim, kBcrUsb3PhyPrim, kBcrUsb4DpPhyPrim},
  {kUsb1HsPhyOff, kUsb1QmpPhyOff, kBcrQusb2Sec, kBcrUsb3PhySec, kBcrUsb41DpPhyPrim},
};

static const char *
ModeName (QmpMode mode)
{
  switch (mode) {
    case kQmpModeUsb3Only:
      return "USB3_ONLY";
    case kQmpModeUsb3Dp:
      return "USB3DP";
    case kQmpModeDpOnly:
      return "DP_ONLY";
    default:
      return "UNK";
  }
}

static QmpMode
MuxToQmpMode (uint32_t mux)
{
  switch (mux) {
    case kUsbcMuxDp4L:
      return kQmpModeDpOnly;
    case kUsbcMuxUsbDp:
      return kQmpModeUsb3Dp;
    case kUsbcMuxUsb2L:
    case kUsbcMuxNone:
    default:
      return kQmpModeUsb3Only;
  }
}

class AcQcomUsbPhy : public IOService {
OSDeclareDefaultStructors (AcQcomUsbPhy)

  public : virtual bool start (IOService *provider) override;
  virtual void     stop (IOService *provider) override;
  virtual void     free () override;
  virtual IOReturn callPlatformFunction (const OSSymbol *functionName, bool waitForFunction, void *param1, void *param2,
                                         void *param3, void *param4) override;

private:
  IOMemoryMap      *mMap         = nullptr;
  volatile uint8_t *mBase        = nullptr;
  IOService        *mGcc         = nullptr;
  IOLock           *mLock        = nullptr;
  const OSSymbol   *mInitPortSym = nullptr;
  const OSSymbol   *mSetTypecSym = nullptr;

  bool     mHsInit[2]  = {false, false};
  bool     mQmpInit[2] = {false, false};
  bool     mUsb2Init   = false;
  bool     mReverse[2] = {false, false};
  QmpMode  mMode[2]    = {kQmpModeUsb3Only, kQmpModeUsb3Only};
  uint32_t mSkipPorts  = 0u;

  static uint32_t rd32 (volatile uint8_t *base, uint32_t off)
  {
    uint32_t v = *(volatile uint32_t *)(base + off);
    __asm__ volatile ("dsb ld" ::: "memory");
    return v;
  }
  static void wr32 (volatile uint8_t *base, uint32_t off, uint32_t val)
  {
    *(volatile uint32_t *)(base + off) = val;
    __asm__ volatile ("dsb sy" ::: "memory");
  }
  static void writeMask (volatile uint8_t *base, uint32_t off, uint32_t mask, uint32_t val)
  {
    uint32_t reg = rd32 (base, off);
    reg          = (reg & ~mask) | (val & mask);
    wr32 (base, off, reg);
    (void)rd32 (base, off);
  }
  static void setBits (volatile uint8_t *base, uint32_t off, uint32_t bits)
  {
    uint32_t reg = rd32 (base, off) | bits;
    wr32 (base, off, reg);
    (void)rd32 (base, off);
  }
  static void clrBits (volatile uint8_t *base, uint32_t off, uint32_t bits)
  {
    uint32_t reg = rd32 (base, off) & ~bits;
    wr32 (base, off, reg);
    (void)rd32 (base, off);
  }
  static void writeTable (volatile uint8_t *base, const QmpRegInit *tbl, uint32_t count)
  {
    for (uint32_t i = 0; i < count; i++) {
      *(volatile uint32_t *)(base + tbl[i].off) = (uint32_t)tbl[i].val;
    }
    __asm__ volatile ("dsb sy" ::: "memory");
  }

  IOReturn gccReset (uint32_t bcrReg, bool assertReset);
  IOReturn gccEnablePhyClks (uint32_t portIdx);
  IOReturn gccSetPipeClk (uint32_t portIdx, bool enable);
  void     queryEcPortState (uint32_t portIdx, bool &outReverse, QmpMode &outMode);
  IOReturn initSnpsHsPhyLocked (uint32_t mmioOff, uint32_t bcrReg, const char *label);
  IOReturn initHsPhyLocked (uint32_t portIdx);
  IOReturn initUsb2UniPhyLocked (uint32_t uniIdx);
  void     powerOffQmpLocked (uint32_t portIdx);
  IOReturn initQmpLocked (uint32_t portIdx, bool reverse, QmpMode mode);
  IOReturn initPort (uint32_t portIdx);
  IOReturn setTypec (uint32_t portIdx, uint32_t ccx, uint32_t mux);
};

OSDefineMetaClassAndStructors (AcQcomUsbPhy, IOService)

  IOReturn AcQcomUsbPhy::gccReset (uint32_t bcrReg, bool assertReset)
{
  if (mGcc == nullptr) {
    return kIOReturnNotReady;
  }
  return mGcc->callPlatformFunction ("AcGccSetReset", true, (void *)(uintptr_t)bcrReg,
                                     (void *)(uintptr_t)(assertReset ? 1u : 0u), nullptr, nullptr);
}

IOReturn
AcQcomUsbPhy::gccEnablePhyClks (uint32_t portIdx)
{
  if (mGcc == nullptr) {
    return kIOReturnNotReady;
  }
  return mGcc->callPlatformFunction ("AcGccEnableUsbPhy", true, (void *)(uintptr_t)portIdx, nullptr, nullptr, nullptr);
}

IOReturn
AcQcomUsbPhy::gccSetPipeClk (uint32_t portIdx, bool enable)
{
  if (mGcc == nullptr) {
    return kIOReturnNotReady;
  }
  return mGcc->callPlatformFunction ("AcGccSetPipeClk", true, (void *)(uintptr_t)portIdx,
                                     (void *)(uintptr_t)(enable ? 1u : 0u), nullptr, nullptr);
}

void
AcQcomUsbPhy::queryEcPortState (uint32_t portIdx, bool &outReverse, QmpMode &outMode)
{
  outReverse = false;
  outMode    = kQmpModeUsb3Only;

  OSDictionary *match = IOService::serviceMatching ("AcHuaweiEc");
  if (match == nullptr) {
    return;
  }
  IOService *ec = IOService::waitForMatchingService (match, 3000000000ULL);
  match->release ();
  if (ec == nullptr) {
    IOLog ("AcQcomUsbPhy: usb_%u EC provider not available, defaulting NORMAL/USB3_ONLY\n", portIdx);
    return;
  }

  uint32_t ccx = kUsbcCcxNone;
  uint32_t mux = kUsbcMuxNone;
  IOReturn kr  = ec->callPlatformFunction ("AcEcGetPortState", false, (void *)(uintptr_t)portIdx, &ccx, &mux, nullptr);
  ec->release ();
  if (kr == kIOReturnSuccess) {
    outReverse = (ccx == kUsbcCcxReverse);
    outMode    = MuxToQmpMode (mux);
    IOLog ("AcQcomUsbPhy: usb_%u EC boot state ccx=%u mux=%u -> rev=%u mode=%s\n", portIdx, ccx, mux,
           outReverse ? 1u : 0u, ModeName (outMode));
  }
}

IOReturn
AcQcomUsbPhy::initSnpsHsPhyLocked (uint32_t mmioOff, uint32_t bcrReg, const char *label)
{
  volatile uint8_t *hsBase = mBase + mmioOff;

  (void)gccReset (bcrReg, true);
  IODelay (150);
  (void)gccReset (bcrReg, false);

  // Exact init sequence from Linux phy-qcom-snps-femto-v2.c (qcom_snps_hsphy_init)
  writeMask (hsBase, kHsCfg0, (1u << 1), (1u << 1));        // UTMI_PHY_CMN_CTRL_OVERRIDE_EN
  writeMask (hsBase, kHsUtmiCtrl5, (1u << 1), (1u << 1));   // POR = 1
  writeMask (hsBase, kHsCtrlCommon0, 0x70u, 0u);            // FSEL_MASK = 0 (19.2 MHz)
  writeMask (hsBase, kHsCtrlCommon1, (1u << 5), (1u << 5)); // PLLBTUNE
  writeMask (hsBase, kHsRefclkCtrl, 0x03u, 0x02u);          // REFCLK_SEL_DEFAULT = 2
  writeMask (hsBase, kHsCtrlCommon1, (1u << 4), (1u << 4)); // VBUSVLDEXTSEL0
  writeMask (hsBase, kHsCtrl1, (1u << 0), (1u << 0));       // VBUSVLDEXT0
  writeMask (hsBase, kHsCtrlCommon2, (1u << 0), (1u << 0)); // VREGBYPASS
  writeMask (hsBase, kHsCtrl2, 0x0Cu, 0x0Cu);               // USB2_SUSPEND_N_SEL | USB2_SUSPEND_N
  writeMask (hsBase, kHsUtmiCtrl0, (1u << 0), (1u << 0));   // SLEEPM
  writeMask (hsBase, kHsCtrlCommon0, (1u << 2), 0u);        // Clear SIDDQ
  writeMask (hsBase, kHsUtmiCtrl5, (1u << 1), 0u);          // Clear POR
  writeMask (hsBase, kHsCtrl2, (1u << 3), 0u);              // Clear USB2_SUSPEND_N_SEL
  writeMask (hsBase, kHsCfg0, (1u << 1), 0u);               // Clear UTMI_PHY_CMN_CTRL_OVERRIDE_EN

  IOLog ("AcQcomUsbPhy: %s HS PHY initialized (cmn0=0x%x ctrl5=0x%x ref=0x%x)\n", label, rd32 (hsBase, kHsCtrlCommon0),
         rd32 (hsBase, kHsUtmiCtrl5), rd32 (hsBase, kHsRefclkCtrl));
  return kIOReturnSuccess;
}

IOReturn
AcQcomUsbPhy::initHsPhyLocked (uint32_t portIdx)
{
  const PortPhyCfg &cfg = kPortCfgs[portIdx];
  IOReturn          kr  = initSnpsHsPhyLocked (cfg.hsOff, cfg.hsBcr, (portIdx == 0u) ? "usb_0" : "usb_1");
  mHsInit[portIdx]      = true;
  return kr;
}

IOReturn
AcQcomUsbPhy::initUsb2UniPhyLocked (uint32_t uniIdx)
{
  const MpUniPhyCfg &cfg    = kUsb2UniCfgs[uniIdx];
  volatile uint8_t  *base   = mBase + cfg.off;
  volatile uint8_t  *serdes = base + kUniSerdesOff;
  volatile uint8_t  *pcs    = base + kUniPcsOff;
  volatile uint8_t  *tx     = base + kUniTxOff;
  volatile uint8_t  *rx     = base + kUniRxOff;
  volatile uint8_t  *pcsUsb = base + kUniPcsUsbOff;

  (void)gccReset (cfg.phyBcr, true);
  (void)gccReset (cfg.phyPhyBcr, true);
  IODelay (50);
  (void)gccReset (cfg.phyBcr, false);
  (void)gccReset (cfg.phyPhyBcr, false);

  // qmp_usb_init()
  setBits (pcs, kPcsPwrDnCtrl, 0x01u);

  // qmp_usb_power_on()
  writeTable (serdes, kSc8280xpUniSerdesTbl,
              (uint32_t)(sizeof (kSc8280xpUniSerdesTbl) / sizeof (kSc8280xpUniSerdesTbl[0])));
  writeTable (tx, kSc8280xpUniTxTbl, (uint32_t)(sizeof (kSc8280xpUniTxTbl) / sizeof (kSc8280xpUniTxTbl[0])));
  writeTable (rx, kSc8280xpUniRxTbl, (uint32_t)(sizeof (kSc8280xpUniRxTbl) / sizeof (kSc8280xpUniRxTbl[0])));
  writeTable (pcs, kSc8280xpUniPcsTbl, (uint32_t)(sizeof (kSc8280xpUniPcsTbl) / sizeof (kSc8280xpUniPcsTbl[0])));
  writeTable (pcsUsb, kSc8280xpUniPcsUsbTbl,
              (uint32_t)(sizeof (kSc8280xpUniPcsUsbTbl) / sizeof (kSc8280xpUniPcsUsbTbl[0])));

  IODelay (20);
  clrBits (pcs, kPcsSwReset, 0x01u);
  setBits (pcs, kPcsStartCtrl, 0x03u);

  uint32_t sts     = 0xFFu;
  uint32_t elapsed = 0u;
  bool     locked  = false;
  for (uint32_t i = 0; i < 50u; i++) {
    sts = rd32 (pcs, kPcsStatus1);
    if ((sts & kPcsPhyStatusBit) == 0u) {
      locked = true;
      break;
    }
    IODelay (200);
    elapsed += 200u;
  }

  IOLog ("AcQcomUsbPhy: usb_2 qmp_uni%u %s pcsSts=0x%02x (%uus)\n", uniIdx, locked ? "LOCKED" : "TIMEOUT", sts,
         elapsed);
  return locked ? kIOReturnSuccess : kIOReturnTimeout;
}

void
AcQcomUsbPhy::powerOffQmpLocked (uint32_t portIdx)
{
  const PortPhyCfg &cfg = kPortCfgs[portIdx];
  volatile uint8_t *pcs = mBase + cfg.qmpOff + kQmpPcsOff;

  setBits (pcs, kPcsSwReset, 0x01u);
  clrBits (pcs, kPcsStartCtrl, 0x03u);
  clrBits (pcs, kPcsPwrDnCtrl, 0x01u);

  (void)gccReset (cfg.qmpPhyBcr, true);
  (void)gccReset (cfg.qmpComBcr, true);
  (void)gccSetPipeClk (portIdx, false);
  IODelay (50);
}

IOReturn
AcQcomUsbPhy::initQmpLocked (uint32_t portIdx, bool reverse, QmpMode mode)
{
  const PortPhyCfg &cfg     = kPortCfgs[portIdx];
  volatile uint8_t *qmpBase = mBase + cfg.qmpOff;
  volatile uint8_t *com     = qmpBase + kQmpComOff;
  volatile uint8_t *txa     = qmpBase + kQmpTxaOff;
  volatile uint8_t *rxa     = qmpBase + kQmpRxaOff;
  volatile uint8_t *txb     = qmpBase + kQmpTxbOff;
  volatile uint8_t *rxb     = qmpBase + kQmpRxbOff;
  volatile uint8_t *serdes  = qmpBase + kQmpSerdesOff;
  volatile uint8_t *pcs     = qmpBase + kQmpPcsOff;
  volatile uint8_t *pcsUsb  = qmpBase + kQmpPcsUsbOff;

  if (mQmpInit[portIdx]) {
    powerOffQmpLocked (portIdx);
  } else {
    (void)gccReset (cfg.qmpPhyBcr, true);
    (void)gccReset (cfg.qmpComBcr, true);
    IODelay (50);
  }

  (void)gccReset (cfg.qmpPhyBcr, false);
  (void)gccReset (cfg.qmpComBcr, false);
  (void)gccEnablePhyClks (portIdx);

  // qmp_combo_com_init()
  setBits (com, kDpComPwrDnCtrl, 0x01u);
  setBits (com, kDpComResetOvrd,
           kSwDpResetMux | kSwDpReset | kSwUsb3ResetMux | kSwUsb3Reset | kSwUsb4ResetMux | kSwUsb4Reset);

  uint32_t typecVal = kTypecPortSelMux | (reverse ? kTypecPortSelVal : 0u);
  wr32 (com, kDpComTypecCtrl, typecVal);

  if (mode == kQmpModeUsb3Dp) {
    wr32 (com, kDpComPhyModeCtrl, kModeUsb3 | kModeDp);
    clrBits (com, kDpComResetOvrd, kSwDpResetMux | kSwDpReset | kSwUsb3ResetMux | kSwUsb3Reset);
  } else if (mode == kQmpModeDpOnly) {
    wr32 (com, kDpComPhyModeCtrl, kModeDp);
    clrBits (com, kDpComResetOvrd, kSwDpResetMux | kSwDpReset);
  } else {
    wr32 (com, kDpComPhyModeCtrl, kModeUsb3);
    clrBits (com, kDpComResetOvrd, kSwUsb3ResetMux | kSwUsb3Reset);
  }

  clrBits (com, kDpComSwiCtrl, 0x03u);
  clrBits (com, kDpComSwReset, 0x01u);
  setBits (pcs, kPcsPwrDnCtrl, 0x01u);

  mQmpInit[portIdx] = true;
  mReverse[portIdx] = reverse;
  mMode[portIdx]    = mode;

  if (mode == kQmpModeDpOnly) {
    IOLog ("AcQcomUsbPhy: usb_%u QMP COM configured rev=%u mode=DP_ONLY (USB3 SS skipped)\n", portIdx,
           reverse ? 1u : 0u);
    return kIOReturnSuccess;
  }

  // qmp_combo_usb_power_on()
  writeTable (serdes, kSc8280xpSerdesTbl, (uint32_t)(sizeof (kSc8280xpSerdesTbl) / sizeof (kSc8280xpSerdesTbl[0])));
  writeTable (txa, kSc8280xpTxTbl, (uint32_t)(sizeof (kSc8280xpTxTbl) / sizeof (kSc8280xpTxTbl[0])));
  writeTable (txb, kSc8280xpTxTbl, (uint32_t)(sizeof (kSc8280xpTxTbl) / sizeof (kSc8280xpTxTbl[0])));
  writeTable (rxa, kSc8280xpRxTbl, (uint32_t)(sizeof (kSc8280xpRxTbl) / sizeof (kSc8280xpRxTbl[0])));
  writeTable (rxb, kSc8280xpRxTbl, (uint32_t)(sizeof (kSc8280xpRxTbl) / sizeof (kSc8280xpRxTbl[0])));
  writeTable (pcs, kSc8280xpPcsTbl, (uint32_t)(sizeof (kSc8280xpPcsTbl) / sizeof (kSc8280xpPcsTbl[0])));
  writeTable (pcsUsb, kSc8280xpPcsUsbTbl, (uint32_t)(sizeof (kSc8280xpPcsUsbTbl) / sizeof (kSc8280xpPcsUsbTbl[0])));

  IODelay (20);
  clrBits (pcs, kPcsSwReset, 0x01u);
  setBits (pcs, kPcsStartCtrl, 0x03u); // SERDES_START | PCS_START

  // Poll PCS_STATUS1.PHYSTATUS (bit 6) == 0 (timeout 10 ms)
  uint32_t sts     = 0xFFu;
  uint32_t elapsed = 0u;
  bool     locked  = false;
  for (uint32_t i = 0; i < 50u; i++) {
    sts = rd32 (pcs, kPcsStatus1);
    if ((sts & kPcsPhyStatusBit) == 0u) {
      locked = true;
      break;
    }
    IODelay (200);
    elapsed += 200u;
  }

  IOLog ("AcQcomUsbPhy: usb_%u QMP %s rev=%u mode=%s typec=0x%x pcsSts=0x%02x (%uus)\n", portIdx,
         locked ? "LOCKED" : "TIMEOUT", reverse ? 1u : 0u, ModeName (mode), rd32 (com, kDpComTypecCtrl), sts, elapsed);
  return locked ? kIOReturnSuccess : kIOReturnTimeout;
}

IOReturn
AcQcomUsbPhy::initPort (uint32_t portIdx)
{
  if ((mBase == nullptr) || (portIdx >= 3u)) {
    return kIOReturnBadArgument;
  }

  if ((mSkipPorts & (1u << portIdx)) != 0u) {
    IOLog ("AcQcomUsbPhy: skipping usb_%u init (reserved by skip-ports=0x%x)\n", portIdx, mSkipPorts);
    return kIOReturnSuccess;
  }

  if (portIdx == 2u) {
    static const char *const kMpHsNames[4] = {"usb_2_hs0", "usb_2_hs1", "usb_2_hs2", "usb_2_hs3"};
    IOLockLock (mLock);
    (void)gccEnablePhyClks (2u);
    if (!mUsb2Init) {
      for (uint32_t i = 0; i < 4u; i++) {
        (void)initSnpsHsPhyLocked (kUsb2HsCfgs[i].off, kUsb2HsCfgs[i].bcr, kMpHsNames[i]);
      }
      for (uint32_t i = 0; i < 2u; i++) {
        (void)initUsb2UniPhyLocked (i);
      }
      mUsb2Init = true;
    }
    IOLockUnlock (mLock);
    return kIOReturnSuccess;
  }

  // Query boot-time CC orientation and mux mode before locking mLock
  bool    reverse = false;
  QmpMode mode    = kQmpModeUsb3Only;
  queryEcPortState (portIdx, reverse, mode);

  IOLockLock (mLock);
  (void)gccEnablePhyClks (portIdx);
  if (!mHsInit[portIdx]) {
    (void)initHsPhyLocked (portIdx);
  }
  IOReturn kr = initQmpLocked (portIdx, reverse, mode);
  IOLockUnlock (mLock);
  return kr;
}

IOReturn
AcQcomUsbPhy::setTypec (uint32_t portIdx, uint32_t ccx, uint32_t mux)
{
  if ((mBase == nullptr) || (portIdx >= 2u)) {
    return kIOReturnBadArgument;
  }

  if ((mSkipPorts & (1u << portIdx)) != 0u) {
    return kIOReturnSuccess;
  }

  // Ignore unplug orientation-none for QMP re-init (matches qmp_combo_typec_switch_set)
  if ((ccx == kUsbcCcxNone) && (mux == kUsbcMuxNone)) {
    return kIOReturnSuccess;
  }

  bool    newRev  = (ccx == kUsbcCcxReverse);
  QmpMode newMode = MuxToQmpMode (mux);

  IOLockLock (mLock);
  if (!mQmpInit[portIdx]) {
    // Store desired state; initPort() will apply it when AcDwc3Xhci starts
    mReverse[portIdx] = newRev;
    mMode[portIdx]    = newMode;
    IOLockUnlock (mLock);
    return kIOReturnSuccess;
  }

  bool effectiveRev = (ccx == kUsbcCcxNone) ? mReverse[portIdx] : newRev;
  if ((effectiveRev == mReverse[portIdx]) && (newMode == mMode[portIdx])) {
    IOLockUnlock (mLock);
    return kIOReturnSuccess;
  }

  IOLog ("AcQcomUsbPhy: usb_%u hotplug switch rev %u->%u mode %s->%s\n", portIdx, mReverse[portIdx] ? 1u : 0u,
         effectiveRev ? 1u : 0u, ModeName (mMode[portIdx]), ModeName (newMode));
  IOReturn kr = initQmpLocked (portIdx, effectiveRev, newMode);
  IOLockUnlock (mLock);
  return kr;
}

bool
AcQcomUsbPhy::start (IOService *provider)
{
  if (!IOService::start (provider)) {
    return false;
  }

  mLock        = IOLockAlloc ();
  mInitPortSym = OSSymbol::withCString ("AcUsbPhyInitPort");
  mSetTypecSym = OSSymbol::withCString ("AcUsbPhySetTypec");
  if ((mLock == nullptr) || (mInitPortSym == nullptr) || (mSetTypecSym == nullptr)) {
    return false;
  }

  mMap = provider->mapDeviceMemoryWithIndex (0);
  if ((mMap == nullptr) || (mMap->getLength () < kMinPhyWinLen)) {
    IOLog ("AcQcomUsbPhy: failed to map PHY MMIO window (len=0x%llx)\n",
           mMap ? (unsigned long long)mMap->getLength () : 0ULL);
    return false;
  }

  mBase = (volatile uint8_t *)mMap->getVirtualAddress ();

  if (OSObject *skipObj = provider->getProperty ("skip-ports")) {
    if (OSData *d = OSDynamicCast (OSData, skipObj)) {
      if (d->getLength () >= 4u) {
        mSkipPorts = *(const uint32_t *)d->getBytesNoCopy ();
      }
    } else if (OSNumber *n = OSDynamicCast (OSNumber, skipObj)) {
      mSkipPorts = n->unsigned32BitValue ();
    }
  }

  OSDictionary *gccMatch = IOService::serviceMatching ("AcQcomGcc");
  if (gccMatch != nullptr) {
    mGcc = IOService::waitForMatchingService (gccMatch, 5000000000ULL);
    gccMatch->release ();
  }
  if (mGcc == nullptr) {
    IOLog ("AcQcomUsbPhy: timed out waiting for AcQcomGcc\n");
    return false;
  }

  IOLog ("AcQcomUsbPhy: mapped PHY MMIO window pa=0x%llx len=0x%llx\n", (unsigned long long)mMap->getPhysicalAddress (),
         (unsigned long long)mMap->getLength ());
  registerService ();
  return true;
}

IOReturn
AcQcomUsbPhy::callPlatformFunction (const OSSymbol *functionName, bool waitForFunction, void *param1, void *param2,
                                    void *param3, void *param4)
{
  if (functionName != nullptr) {
    if (functionName == mInitPortSym) {
      return initPort ((uint32_t)(uintptr_t)param1);
    }
    if (functionName == mSetTypecSym) {
      return setTypec ((uint32_t)(uintptr_t)param1, (uint32_t)(uintptr_t)param2, (uint32_t)(uintptr_t)param3);
    }
  }

  return IOService::callPlatformFunction (functionName, waitForFunction, param1, param2, param3, param4);
}

void
AcQcomUsbPhy::stop (IOService *provider)
{
  IOService::stop (provider);
}

void
AcQcomUsbPhy::free ()
{
  if (mGcc != nullptr) {
    mGcc->release ();
    mGcc = nullptr;
  }
  if (mMap != nullptr) {
    mMap->release ();
    mMap = nullptr;
  }
  if (mInitPortSym != nullptr) {
    mInitPortSym->release ();
    mInitPortSym = nullptr;
  }
  if (mSetTypecSym != nullptr) {
    mSetTypecSym->release ();
    mSetTypecSym = nullptr;
  }
  if (mLock != nullptr) {
    IOLockFree (mLock);
    mLock = nullptr;
  }
  IOService::free ();
}
