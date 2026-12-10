#pragma once

// Master switch for the diagnostic helpers added while bringing up the
// NTP-over-SLIP stack.  All diagnostic state, progress reporting and on-screen
// rendering compile away unless SLIP_DIAGNOSTICS is defined (e.g. via
// -DSLIP_DIAGNOSTICS).  The helpers are purely observational: turning them off
// has no effect on driver or socket behaviour.
//
// SLIP_TX_STAGE_DEBUG further enables the OLED drawing itself, so diagnostics
// state can be kept for inspection without spending I2C transactions on a
// display refresh.  It is meaningful only when SLIP_DIAGNOSTICS is enabled.
#ifdef SLIP_DIAGNOSTICS
#define SLIP_DIAGNOSTICS_ENABLED 1
#else
#define SLIP_DIAGNOSTICS_ENABLED 0
#endif

#if SLIP_DIAGNOSTICS_ENABLED
#ifdef SLIP_TX_STAGE_DEBUG
#define SLIP_TX_STAGE_DEBUG_ENABLED 1
#else
#define SLIP_TX_STAGE_DEBUG_ENABLED 0
#endif

// Record a transmit stage and refresh the diagnostic display. Compiles to
// nothing when diagnostics are disabled.
void Set_Slip_Stage(uint32_t stage);
#define SLIP_STAGE(n) Set_Slip_Stage((n))

// How far the last Send_To() got before a crash. The abort marker in the
// process manager renders this as a row of bars.
extern volatile uint32_t gSlipTxStage;

// Raw MiniUART register snapshot taken right after On_Register configures 115200.
extern volatile uint32_t gUartDiagCntl;
extern volatile uint32_t gUartDiagLsr;
extern volatile uint32_t gUartDiagBaud;

// Worst TX-ready poll count and the last LSR seen while sending.
extern volatile uint32_t gUartMaxTxPolls;
extern volatile uint32_t gUartLastLsr;

// Renders the current transmit stage and UART state to the OLED. Only has an
// effect when SLIP_TX_STAGE_DEBUG is defined as well.
void Draw_Slip_Tx_Stage();

// Renders the abort marker (last transmit stage) on the OLED.
void Draw_Slip_Abort_Stage();
#else
#define SLIP_STAGE(n) ((void)0)
#endif // SLIP_DIAGNOSTICS_ENABLED
