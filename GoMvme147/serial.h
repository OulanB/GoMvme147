//
//  serial.h
//  Mvme147
//
//  Created by Olivier De Smet on 23/11/2026. & Claude
//
//  Corrected Z85C30/Z85X30 asynchronous serial-port model.
//
//  Scope (from serial.c description):
//    - two Z85C30 chips, two channels each (A and B)
//    - asynchronous mode only
//    - 8 data bits, no parity/framing/CRC/SDLC/synchronous handling
//    - no clock/encoding/baud-rate simulation
//    - terminal data is taken from the terminal input queue (Terminal_GetInput) at
//      the speed of the line, one character when the receive FIFO is empty,
//      or injected directly with Serial_receive(); read from RR8
//    - transmitted bytes are sent with Terminal_Send()
//    - interrupts are signalled with Io_Int(IO_INT_SERIAL, level)
//
//  Channel index convention: r[0] = channel A, r[1] = channel B.
//  Bus register convention (same as serial.c):
//    reg 0 = channel B control, reg 1 = channel B data
//    reg 2 = channel A control, reg 3 = channel A data
//
#ifndef SERIAL_H
#define SERIAL_H

#include <stdbool.h>
#include "terminal.h"

// Interrupt-source identifiers. Values are the actual RR3 bit positions,
// so (1u << irq) addresses the corresponding IP bit directly.
// Z8530 RR3 : D5 A Rx, D4 A Tx, D3 A Ext/Status, D2 B Rx, D1 B Tx, D0 B Ext/Status,
// D7-D6 = 0.  Decreasing priority from D5 (A Rx) to D0 (B Ext).
typedef enum {
    Z_CHANA_RX_INT  = 5,   // RR3 D5 (highest priority)
    Z_CHANA_TX_INT  = 4,   // RR3 D4
    Z_CHANA_EXT_INT = 3,   // RR3 D3
    Z_CHANB_RX_INT  = 2,   // RR3 D2
    Z_CHANB_TX_INT  = 1,   // RR3 D1
    Z_CHANB_EXT_INT = 0    // RR3 D0 (lowest priority)
} Z_INT;

// Register indices used by the pointer mechanism.
enum {
    SCC_WR0 = 0, SCC_WR1, SCC_WR2, SCC_WR3, SCC_WR4, SCC_WR5, SCC_WR6, SCC_WR7,
    SCC_WR8, SCC_WR9, SCC_WR10, SCC_WR11, SCC_WR12, SCC_WR13, SCC_WR14, SCC_WR15
};

// Frequently used bit masks.
#define SCC_WR0_RP_MASK      0x07u
#define SCC_WR0_CMD_MASK     0x38u
#define SCC_WR0_CRC_MASK     0xC0u
#define SCC_WR1_RX_MODE_MASK 0x18u
#define SCC_WR1_TX_IE        0x02u
#define SCC_WR1_EXT_IE       0x01u
#define SCC_WR3_RX_ENABLE    0x01u
#define SCC_WR3_AUTO_ENABLE  0x20u
#define SCC_WR5_TX_ENABLE    0x08u
#define SCC_WR5_RTS          0x02u
#define SCC_WR5_DTR          0x80u
#define SCC_WR9_MIE          0x08u
#define SCC_WR9_SIACK        0x20u
#define SCC_WR9_VIS          0x01u
#define SCC_WR9_NV           0x02u
#define SCC_WR9_SHSL         0x10u
#define SCC_WR14_DTR_REQ     0x04u
#define SCC_WR15_WR7P        0x01u
#define SCC_WR7P_EXT_READ    0x40u

// One Z85C30 channel.
typedef struct {
    BYTE w[16];             // WR0..WR15
    BYTE w7p;               // WR7' (85C30 meaning)

    // Receive FIFO: CMOS Z85C30 is 3 bytes deep.
    BYTE rx_fifo[3];
    BYTE rx_head;
    BYTE rx_tail;
    BYTE rx_count;
    QWORD rx_next;          // System.cycles at which the next terminal character may arrive
    QWORD rx_poll;          // next look at the terminal input queue while it is empty
    bool rts_seen;          // RTS asserted at least once since the last reset : its later deassertion
                            // means "receiver not ready" (hardware flow control, stty crtscts)

    // Transmit buffer: CMOS Z85C30 is 1 byte deep, followed by the
    // transmit shift register (one character time per byte).
    BYTE tx_data;
    bool tx_full;
    bool tx_shift_busy;     // a character is being shifted out
    BYTE tx_shift_data;
    QWORD tx_shift_end;     // System.cycles at which the shift register is free again

    // Status/interrupt state.
    bool tx_eom;            // RR0 D6, always 1 in asynchronous mode
    bool all_sent;          // RR1 D0
    bool ip_rx;             // receive IP: image computed by scc_rx_refresh() (do not write elsewhere)
    bool ip_tx;             // transmit IP: raised when the buffer becomes empty with TxIE = 1
    bool ip_ext;            // external/status IP
    bool rx_special;        // special receive condition (overrun) latched until Error Reset
    bool overrun;           // RR1 D5, latched until Error Reset
    bool rx_first_pending;  // WR1 mode 01: first-character interrupt armed
    bool rx_first_ip;       // WR1 mode 01: first-character IP latched (cleared when that char is read)
    bool ext_latched;       // external/status latches closed
    
    char name[8];
    TERMINAL *terminal;
    BYTE w_last[16];             // W0..W15
    BYTE r_last[16];             // R0..R15
} Z8530;

// One Z85C30 chip: two channels plus the shared register pointer.
typedef struct SERIAL {
    Z8530 r[2];             // r[0] = channel A, r[1] = channel B
    BYTE rp;                // shared register pointer, 0..15
    BYTE vect;              // last vector returned by RR2B
    BYTE ius;               // interrupt-under-service bits (RR3 bit positions)
    int mask;               // optional IP mask; default 0x3F (all six sources)
    bool irq_line;          // /INT of THIS chip (the line seen by the PCC is the OR of both SCCs)
    char name[6];
} SERIAL;

void Serial_Init(SERIAL *s, TERMINAL *termA, TERMINAL *termB, char *name);
void Serial_Reset(SERIAL *s, int chan, bool hard);

void Serial_Write(SERIAL *s, int reg, BYTE data);
BYTE Serial_Read(SERIAL *s, int reg);
BYTE Serial_Peek(SERIAL *s, int chan, int reg, bool *valid);   // debugger: read register, no side effect

void Serial_Receive(SERIAL *s, int chan, BYTE data);
void Serials_Do(void);
bool Serials_Busy(void);           // a channel is transmitting or receiving (turbo: not idle time)

#endif // SERIAL_H
