//
//  serial.c
//  Mvme147
//
//  Created by Olivier De Smet on 23/11/2026. & Claude
//  based on the mame model
//
//  Corrected asynchronous-only Z85C30/Z85X30 serial-port model.
//
//  This file intentionally keeps the same external entry points as serial.c:
//      Serial_Init(), Serial_Reset(), Serial_Write(), Serial_Read(),
//      Serial_receive(), Serials_Do()
//
//  It implements the parts of the Z85C30 that matter for the Mvme147 serial
//  ports described in serial.c:
//    - Z85X30 register-pointer access (WR0 D2-D0, Point High)
//    - WR0 commands, WR1 interrupt modes, WR3/WR5 enables, WR9 reset/MIE
//    - WR15 WR7' selector and 85C30 extended-read mapping
//    - 3-byte receive FIFO and 1-byte transmit buffer
//    - RR0/RR1/RR2/RR3 status and interrupt vector modification
//    - asynchronous 8-bit data only; no parity, framing, CRC, SDLC or clocks
//    - RTS/CTS and DCD/DSR/DTR are kept in the "no trouble" state
//
#include <string.h>

#include "system.h"
#include "snapshot.h"
#include "serial.h"

// #define DEBUG_TX_TIME

// #define DEBUG_SERIAL

// Line timing (transmit AND receive from the terminal input queue).
// The baud rate programmed in the SCC (WR12/WR13) is not used : the guest
// does not see the difference, it only changes the speed of the display.
// Transmit timing : a character stays one character time in the transmit
// shift register (start + 8 data + stop = 10 bits).  The transmit buffer can
// only be emptied (TBE = 1, TxIP) when the shift register is free, as on the
// real chip.  0 = instantaneous transmission (old behaviour, no timing).
#ifndef SCC_TX_BAUD
#define SCC_TX_BAUD 19200               // default value of System.serial_baud (SERIAL_BAUD)
#endif

// #define DEBUG_SERIAL_IRQ


// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------

static bool scc_valid_chan(int chan)
{
    return chan == 0 || chan == 1;
}

static bool scc_auto_enables(const Z8530 *ch)
{
    return (ch->w[SCC_WR3] & SCC_WR3_AUTO_ENABLE) != 0;
}

// /DCD is an active-Low input.  In the Mvme147 model the terminal side is
// always present, so carrier detect is always asserted.  RR0 D3 is set when
// the pin is Low (asserted).
static bool scc_dcd_asserted(const Z8530 *ch)
{
    (void)ch;
    return true;
}

// /RTS is looped to /CTS.  RR0 D5 is set when /CTS is Low (asserted).
// With Auto Enable, /RTS is also held Low while the transmitter has data.
static bool scc_cts_asserted(const Z8530 *ch)
{
    bool rts_bit = (ch->w[SCC_WR5] & SCC_WR5_RTS) != 0;
    bool auto_en = scc_auto_enables(ch);

    return rts_bit || (auto_en && ch->tx_full);
}

static bool scc_rx_active(const Z8530 *ch)
{
    if ((ch->w[SCC_WR3] & SCC_WR3_RX_ENABLE) == 0)
        return false;
    if (scc_auto_enables(ch))
        return scc_dcd_asserted(ch);
    return true;
}

static bool scc_tx_active(const Z8530 *ch)
{
    if ((ch->w[SCC_WR5] & SCC_WR5_TX_ENABLE) == 0)
        return false;
    if (scc_auto_enables(ch))
        return scc_cts_asserted(ch);
    return true;
}

static BYTE scc_rr0(const Z8530 *ch)
{
    BYTE v = 0;

    // D7 Break/Abort: not modelled in asynchronous 8-bit mode.
    if (ch->tx_eom)
        v |= 0x40;                       // D6 Tx Underrun/EOM, always 1 in async
    if (scc_cts_asserted(ch))
        v |= 0x20;                       // D5 CTS (active Low -> bit set)
    // D4 Sync/Hunt: asynchronous /SYNC input, held inactive.
    if (scc_dcd_asserted(ch))
        v |= 0x08;                       // D3 DCD (active Low -> bit set)
    if (!ch->tx_full)
        v |= 0x04;                       // D2 Tx Buffer Empty
    // D1 Zero Count: no BRG simulation.
    if (ch->rx_count != 0)
        v |= 0x01;                       // D0 Rx Character Available

    return v;
}

static BYTE scc_rr1(const Z8530 *ch)
{
    BYTE v = 0x06;                       // D3-D1 residue code = 011

    if (ch->overrun)
        v |= 0x20;                       // D5 Rx Overrun Error
    if (ch->all_sent)
        v |= 0x01;                       // D0 All Sent

    return v;
}

static BYTE scc_rr15(const Z8530 *ch)
{
    // D0 is the WR7' selector and is not returned by RR15.
    return ch->w[SCC_WR15] & 0xFEu;
}

static BYTE scc_ip_all(const SERIAL *s)
{
    BYTE ip = 0;

    if (s->r[0].ip_rx)
        ip |= (1u << Z_CHANA_RX_INT);
    if (s->r[0].ip_tx)
        ip |= (1u << Z_CHANA_TX_INT);
    if (s->r[0].ip_ext)
        ip |= (1u << Z_CHANA_EXT_INT);
    if (s->r[1].ip_rx)
        ip |= (1u << Z_CHANB_RX_INT);
    if (s->r[1].ip_tx)
        ip |= (1u << Z_CHANB_TX_INT);
    if (s->r[1].ip_ext)
        ip |= (1u << Z_CHANB_EXT_INT);

    return ip;
}

static bool scc_source_enabled(const SERIAL *s, int bit)
{
    const Z8530 *ch;
    BYTE wr1;

    if (bit == Z_CHANA_RX_INT || bit == Z_CHANA_TX_INT || bit == Z_CHANA_EXT_INT)
        ch = &s->r[0];
    else
        ch = &s->r[1];

    wr1 = ch->w[SCC_WR1];

    switch (bit) {
    case Z_CHANA_RX_INT:
    case Z_CHANB_RX_INT:
        return (wr1 & SCC_WR1_RX_MODE_MASK) != 0;
    case Z_CHANA_TX_INT:
    case Z_CHANB_TX_INT:
        return (wr1 & SCC_WR1_TX_IE) != 0;
    case Z_CHANA_EXT_INT:
    case Z_CHANB_EXT_INT:
        // Master external/status enable plus at least one individual source.
        return (wr1 & SCC_WR1_EXT_IE) != 0 &&
               (ch->w[SCC_WR15] & 0xFAu) != 0;
    default:
        return false;
    }
}

// highest set bit (= highest priority in RR3 order), -1 if none
static int scc_highest_set(BYTE value)
{
    int i;

    for (i = 7; i >= 0; i--) {
        if (value & (1u << i))
            return i;
    }
    return -1;
}

// Highest-priority pending source.  RR3 bit order is priority order:
// bit 5 = A Rx (highest), bit 0 = B Ext (lowest).
// If honor_ius is true, sources at or below the highest IUS are masked.
static int scc_highest_pending(const SERIAL *s, bool honor_ius)
{
    BYTE ip = scc_ip_all(s);
    int first_ius = -1;
    int bit;

    if (honor_ius)
        first_ius = scc_highest_set(s->ius & 0x3Fu);

    for (bit = 5; bit >= 0; bit--) {
        if (first_ius >= 0 && bit <= first_ius)
            break;
        if ((ip & (1u << bit)) == 0)
            continue;
        if ((s->mask & (1u << bit)) == 0)
            continue;
        if (!scc_source_enabled(s, bit))
            continue;
        return bit;
    }

    return -1;
}

static BYTE scc_status_for_source(const SERIAL *s, int bit)
{
    switch (bit) {
    case Z_CHANA_RX_INT:
        return s->r[0].rx_special ? 7u : 6u;
    case Z_CHANA_TX_INT:
        return 4u;
    case Z_CHANA_EXT_INT:
        return 5u;
    case Z_CHANB_RX_INT:
        return s->r[1].rx_special ? 3u : 2u;
    case Z_CHANB_TX_INT:
        return 0u;
    case Z_CHANB_EXT_INT:
        return 1u;
    default:
        return 0u;
    }
}

// Insert the 3-bit status code into V1-V3 or V4-V6.
// Low group:  V3 V2 V1 = status bits 2 1 0.
// High group: V4 V5 V6 = status bits 2 1 0 (bit-reversed placement).
static BYTE scc_modify_vector(BYTE vec, BYTE status, bool high)
{
    if (high) {
        BYTE perm = 0;

        if (status & 4u)
            perm |= 0x10u;               // V4
        if (status & 2u)
            perm |= 0x20u;               // V5
        if (status & 1u)
            perm |= 0x40u;               // V6
        return (BYTE)((vec & 0x8Fu) | perm);
    }

    return (BYTE)((vec & 0xF1u) | ((status & 7u) << 1));
}

static void scc_rx_arm_check(Z8530 *ch)
{
    // WR1 mode 01: the first character (or a character already in the FIFO)
    // raises the receive IP once (latched until that character is read).
    if ((ch->w[SCC_WR1] & SCC_WR1_RX_MODE_MASK) == 0x08u &&
        ch->rx_first_pending && ch->rx_count != 0) {
        ch->rx_first_ip = true;
        ch->rx_first_pending = false;
    }
}

// Receive IP = condition depending on the WR1 receive interrupt mode
// (SCC User's Manual 2.4.7 / 5.2.2) :
//   00 : never (IE = 0 -> IP is never set)
//   01 : first character latched, or special condition
//   10 : a character is at the FIFO exit (includes characters already in the
//        FIFO when the mode is selected), or special condition
//   11 : special condition only
static bool scc_rx_condition(const Z8530 *ch)
{
    switch (ch->w[SCC_WR1] & SCC_WR1_RX_MODE_MASK) {
    case 0x08u: return ch->rx_first_ip || ch->rx_special;
    case 0x10u: return (ch->rx_count != 0) || ch->rx_special;
    case 0x18u: return ch->rx_special;
    default:    return false;
    }
}

// Recompute the receive IP image of both channels of a chip.
static void scc_rx_refresh(SERIAL *s)
{
    int i;

    for (i = 0; i < 2; i++) {
        scc_rx_arm_check(&s->r[i]);
        s->r[i].ip_rx = scc_rx_condition(&s->r[i]);
    }
}

static void scc_update_irq(SERIAL *s);
static void scc_drive_shared_line(void);
static int scc_shared_level;

// ---------------------------------------------------------------------------
// Receive path
// ---------------------------------------------------------------------------

static void scc_receive(Z8530 *ch, BYTE data)
{
    BYTE mode;
    bool overrun = false;

    if (!scc_rx_active(ch))
        return;

    if (ch->rx_count < 3) {
        ch->rx_fifo[ch->rx_head] = data;
        ch->rx_head = (BYTE)((ch->rx_head + 1) % 3);
        ch->rx_count++;
    } else {
        // CMOS Z85C30 receive FIFO is 3 bytes deep.  A fourth byte is an
        // overrun; keep the existing data and flag the condition.
        overrun = true;
        ch->overrun = true;
        ch->rx_special = true;
    }

    (void)mode;
    (void)overrun;
    // The receive IP is derived from the FIFO / special-condition state by
    // scc_rx_refresh() (mode 01 arming is done there too).
    scc_rx_arm_check(ch);
}

// Pop one byte from the receive FIFO.  This is the serial_get() operation
// described in serial.c.
static bool scc_serial_get(Z8530 *ch, BYTE *data) {
    BYTE mode;

    if (ch->rx_count == 0) {
        *data = 0x00;
        return false;
    }
    *data = ch->rx_fifo[ch->rx_tail];
    ch->rx_tail = (BYTE)((ch->rx_tail + 1) % 3);
    ch->rx_count--;

    mode = ch->w[SCC_WR1] & SCC_WR1_RX_MODE_MASK;

    // mode 01 : the first-character IP is reset when this character is removed.
    // Modes 10 / 11 : the IP follows the FIFO / special condition (scc_rx_refresh).
    if (mode == 0x08u)
        ch->rx_first_ip = false;

    return true;
}

// ---------------------------------------------------------------------------
// Transmit path
// ---------------------------------------------------------------------------

static bool z85c30_send(Z8530 *ch, BYTE data)
{
    if (ch->terminal == NULL)
        return false;
    Terminal_Send(ch->terminal, data);
    return true;
}

// Duration of one character in CPU cycles.
static QWORD scc_char_cycles(void)
{
    // System.serial_baud (SERIAL_BAUD line of the configuration file):
    // transmit and receive rate, 0 = instantaneous.
    DWORD baud = System.serial_baud;
    if (baud == 0)
        return 0;
    QWORD f = (QWORD)System_FreqEff();
    return f * 10u / baud;
}

// Ask for a service of the channels at the next instruction (a register access may have
// started a transmission, enabled a receiver or emptied the receive FIFO).
static void scc_kick(void)
{
    System.Io.Serials_next = 0;
    System.Io.next_event = 0;           // s88 (B1): also lower the single device deadline
}

static void deadline_min(QWORD *next, QWORD t)
{
    if (t < *next)
        *next = t;
}

// Transmitter of one channel. Returns true when the interrupt state may have changed;
// lowers *next to the end of the character being shifted out.
static bool scc_service_tx(Z8530 *ch, QWORD now, QWORD *next)
{
    bool changed = false;

    // 1. End of the character in the transmit shift register.
    if (ch->tx_shift_busy && now >= ch->tx_shift_end) {
        ch->tx_shift_busy = false;
        // Local Loopback (WR14 D4): internal transmitter output is also
        // routed to the receiver.  TxD remains connected to the terminal.
        if (ch->w[SCC_WR14] & 0x10u) {
            scc_receive(ch, ch->tx_shift_data);
            changed = true;
        }
    }

    // 2. Transmit buffer -> shift register (only when the shift register is free).
    if (!ch->tx_shift_busy && ch->tx_full && scc_tx_active(ch)) {
        BYTE data = ch->tx_data;

        if (z85c30_send(ch, data)) {     // terminal absent: keep the byte
            ch->tx_full = false;
            ch->tx_data = 0;
            ch->tx_shift_busy = true;
            ch->tx_shift_data = data;
            ch->tx_shift_end = now + scc_char_cycles();

            // NMOS/CMOS SCC (manual 2.4.8.1) : TxIP is set when the transmit
            // buffer BECOMES empty, and only if TxIE (WR1 D1) is set at that
            // time.  If the IE is not set, the IP is never set (2.4.4.3).
            if (ch->w[SCC_WR1] & SCC_WR1_TX_IE) {
                ch->ip_tx = true;
                changed = true;
#ifdef DEBUG_TX_TIME
    fprintf(stderr, "TxIP %s cyc=%llu\n", ch->name, (unsigned long long)System.cycles);
#endif
            }
        }
    }

    // RR1 D0 All Sent : buffer and shift register empty.
    ch->all_sent = !ch->tx_full && !ch->tx_shift_busy;

    if (ch->tx_shift_busy)
        deadline_min(next, ch->tx_shift_end);
    return changed;
}

// ---------------------------------------------------------------------------
// Receive from the terminal (SDL keyboard and/or host pty)
// ---------------------------------------------------------------------------

// One character per character time, and only when the receive FIFO is empty :
// a paste in the terminal can never overrun the 3-byte FIFO, the rest waits in
// the terminal queue (or in the pty of the host).  Nothing is taken while the
// receiver is disabled.
// Hardware flow control : the terminal side honours /RTS like a modem or a terminal
// with RTS/CTS.  When the driver deasserts RTS (NetBSD zstty with crtscts : its ring
// buffer or the tty input queue is nearly full), nothing is sent ; the characters wait
// in the terminal queue or in the host pty.  Only after RTS has been asserted once,
// so a program that never drives RTS (147Bug) is not blocked, and only while DTR is
// asserted : when NetBSD halts it drops DTR and RTS together and leaves WR1 / WR3 as they
// are (WR5 EA -> 68), and 147Bug, which drives neither, must still receive.
// Receiver of one channel. Returns true when a character entered the FIFO; lowers *next
// to the moment the next character may arrive (character time after the last one), or to
// the next look at an empty input queue (poll). Nothing is due while the FIFO holds a
// character or the receiver is disabled: reading the data register or writing a control
// register asks for a service (scc_kick).
static bool scc_service_rx(Z8530 *ch, QWORD now, QWORD poll, QWORD *next)
{
    int c;

    if (ch->terminal == NULL || !scc_rx_active(ch) || ch->rx_count != 0)
        return false;
    if (now < ch->rx_next) {                    // previous character still arriving
        deadline_min(next, ch->rx_next);
        return false;
    }
    if (now < ch->rx_poll) {                    // input queue was empty a moment ago
        deadline_min(next, ch->rx_poll);
        return false;
    }
    if (ch->rts_seen && ((ch->w[SCC_WR5] & (SCC_WR5_DTR | SCC_WR5_RTS)) == SCC_WR5_DTR)) {
        ch->rx_poll = now + poll;               // receiver not ready (DTR asserted, RTS deasserted)
        deadline_min(next, ch->rx_poll);
        return false;
    }
    c = Terminal_GetInput(ch->terminal);
    if (c < 0) {
        ch->rx_poll = now + poll;
        deadline_min(next, ch->rx_poll);
        return false;
    }
    scc_receive(ch, (BYTE)c);
    ch->rx_next = now + scc_char_cycles();
    ch->rx_poll = 0;
    return true;                                // next: when the guest has read the FIFO
}

// ---------------------------------------------------------------------------
// Register write path
// ---------------------------------------------------------------------------

static void scc_reset_channel(SERIAL *s, int chan, bool hard)
{
    Z8530 *ch = &s->r[chan];

    ch->w[SCC_WR0] = 0x00;
    ch->w[SCC_WR1] &= 0x24u;             // preserve undefined D5/D2
    ch->w[SCC_WR3] &= 0xFEu;             // clear Rx enable only
    ch->w[SCC_WR4] |= 0x04u;             // D2=1 keeps /SYNC known
    ch->w[SCC_WR5] &= 0x61u;             // clear DTR/break/Tx enable/CRC/RTS
    ch->rts_seen = false;
    ch->w7p = 0x20u;                     // 85C30 WR7' reset value

    if (hard) {
        ch->w[SCC_WR10] = 0x00;
        ch->w[SCC_WR11] = 0x08u;         // Rx=/RTxC, Tx=/TRxC, /TRxC input
    } else {
        ch->w[SCC_WR10] &= 0x60u;        // preserve encoding bits
    }

    ch->w[SCC_WR14] = 0x60u;             // DPLL disabled, no loopback/echo
    ch->w[SCC_WR15] = 0xF8u;

    ch->rx_head = ch->rx_tail = ch->rx_count = 0;
    ch->rx_next = 0;
    ch->rx_poll = 0;
    ch->tx_data = 0;
    ch->tx_full = false;
    ch->tx_shift_busy = false;
    ch->tx_eom = true;
    ch->all_sent = true;

    ch->ip_rx = false;
    ch->ip_tx = false;
    ch->ip_ext = false;
    ch->rx_special = false;
    ch->overrun = false;
    ch->rx_first_pending = false;
    ch->rx_first_ip = false;
    ch->ext_latched = false;

    s->ius &= (BYTE)~(chan == 0 ? 0x38u : 0x07u);       // A = D5-D3, B = D2-D0

    if (hard)
        s->rp = 0;
}

void Serial_Reset(SERIAL *s, int chan, bool hard)
{
    if (!scc_valid_chan(chan))
        return;

    scc_reset_channel(s, chan, hard);
    scc_update_irq(s);
    scc_kick();
}

static void scc_write_data(Z8530 *ch, BYTE data)
{
    // One-byte transmit buffer.  A write while full is discarded, matching
    // the 85C30 one-slot buffer behavior.
    if (ch->tx_full) {
#ifdef DEBUG_SERIAL
        fprintf(stderr, " full \n");
#endif
        return;
    }
    ch->tx_data = data;
    ch->tx_full = true;
    ch->all_sent = false;
#ifdef DEBUG_TX_TIME
    fprintf(stderr, "TX %s '%c' cyc=%llu\n", ch->name, (data>=32&&data<127)?data:'.',
            (unsigned long long)System.cycles);
#endif
    // Writing data clears TxIP (manual 2.4.8.1).
    ch->ip_tx = false;
//    fprintf(stderr, " ok\n");
}

static void scc_write_control(SERIAL *s, int chan, int reg, BYTE data) {
    Z8530 *ch = &s->r[chan];

    switch (reg) {
        case SCC_WR0: {
            BYTE cmd = (BYTE)((data & SCC_WR0_CMD_MASK) >> 3);
            BYTE crc = (BYTE)((data & SCC_WR0_CRC_MASK) >> 6);

            ch->w[SCC_WR0] = data;
            s->rp = (BYTE)(data & SCC_WR0_RP_MASK);
#ifdef DEBUG_SERIAL
            if (ch->w_last[SCC_WR0] != data) {
                fprintf(stderr, "WR0%c (%s) <- %02X\n", 65+chan, s->name, data);
                ch->w_last[SCC_WR0] = data;
            }
#endif
            switch (cmd) {
                case 0:                          // Null
                    break;
                case 1:                          // Point High
                    s->rp = (BYTE)(s->rp + 8);
                    break;
                case 2:                          // Reset External/Status Interrupts
                    ch->ip_ext = false;
                    ch->ext_latched = false;
                    break;
                case 3:                          // Send Abort (SDLC; harmless in async)
                    ch->tx_eom = true;
                    ch->tx_full = false;
                    ch->all_sent = true;
                    break;
                case 4:                          // Enable Int on Next Rx Character
                    ch->rx_first_pending = true;
                    scc_rx_arm_check(ch);
                    break;
                case 5:                          // Reset Tx Interrupt Pending
                    ch->ip_tx = false;           // until the next char empties the buffer
                    break;
                case 6:                          // Error Reset
                    ch->overrun = false;
                    ch->rx_special = false;      // receive IP re-evaluated (mode 10 : FIFO)
                    break;
                case 7: {                        // Reset Highest IUS
                    int first = scc_highest_set(s->ius & 0x3Fu);
                    if (first >= 0)
                        s->ius &= (BYTE)~(1u << first);
                    break;
            }
            default:
                break;
            }

            switch (crc) {
            case 0:                          // Null
                break;
            case 1:                          // Reset Rx CRC Checker (ignored)
                break;
            case 2:                          // Reset Tx CRC Generator (ignored)
                break;
            case 3:                          // Reset Tx Underrun/EOM Latch
                ch->tx_eom = false;
                break;
            default:
                break;
            }
            break;
        }

        case SCC_WR1: {
#ifdef DEBUG_SERIAL
            fprintf(stderr, "WR1%c (%s) <- %02X\n", 65+chan, s->name, data);
#endif
            BYTE old_mode = ch->w[SCC_WR1] & SCC_WR1_RX_MODE_MASK;
            BYTE new_mode;

            ch->w[SCC_WR1] = data;
            new_mode = data & SCC_WR1_RX_MODE_MASK;

            if (new_mode == 0x08u && old_mode != 0x08u)
                ch->rx_first_pending = true;
            else if (new_mode != 0x08u) {
                ch->rx_first_pending = false;
                ch->rx_first_ip = false;
            }
            if (new_mode == 0x00u)                  // Rx interrupts disabled:
                ch->rx_special = false;             // pending special condition dropped (5.2.2)

            scc_rx_arm_check(ch);
            // No TxIP here : enabling TxIE while the buffer is already empty
            // does not set TxIP (manual 2.4.8.1).
            break;
        }

        case SCC_WR2:                        // shared interrupt vector
#ifdef DEBUG_SERIAL
            fprintf(stderr, "WR2%c (%s) <- %02X\n", 65+chan, s->name, data);
#endif
            s->r[0].w[SCC_WR2] = data;
            s->r[1].w[SCC_WR2] = data;
            break;

        case SCC_WR3:
#ifdef DEBUG_SERIAL
            fprintf(stderr, "WR3%c (%s) <- %02X\n", 65+chan, s->name, data);
#endif
            ch->w[SCC_WR3] = data;
            break;

        case SCC_WR4:
#ifdef DEBUG_SERIAL
            fprintf(stderr, "WR4%c (%s) <- %02X\n", 65+chan, s->name, data);
#endif
            ch->w[SCC_WR4] = data;
            break;

        case SCC_WR5:
#ifdef DEBUG_SERIAL
            fprintf(stderr, "WR5%c (%s) <- %02X\n", 65+chan, s->name, data);
#endif
            ch->w[SCC_WR5] = data;
            if (data & SCC_WR5_RTS)
                ch->rts_seen = true;
            break;

        case SCC_WR6:
#ifdef DEBUG_SERIAL
            fprintf(stderr, "WR6%c (%s) <- %02X\n", 65+chan, s->name, data);
#endif
            ch->w[SCC_WR6] = data;
            break;

        case SCC_WR7:
            if (ch->w[SCC_WR15] & SCC_WR15_WR7P) {
#ifdef DEBUG_SERIAL
                fprintf(stderr, "WR7%c' (%s) <- %02X\n", 65+chan, s->name, data);
#endif
                ch->w7p = data;
            } else {
#ifdef DEBUG_SERIAL
                fprintf(stderr, "WR7%c (%s) <- %02X\n", 65+chan, s->name, data);
#endif
                ch->w[SCC_WR7] = data;
            }
            break;

        case SCC_WR8:                        // pointer-high 0
#ifdef DEBUG_SERIAL
            fprintf(stderr, "WR8%c (%s) <- %02X\n", 65+chan, s->name, data);
#endif
            scc_write_data(ch, data);
            break;

        case SCC_WR9: {
            BYTE old = ch->w[SCC_WR9];
            BYTE cmd = (BYTE)((data >> 6) & 3u);
            BYTE new9;
#ifdef DEBUG_SERIAL
            fprintf(stderr, "WR9%c (%s) <- %02X\n", 65+chan, s->name, data);
#endif
            if (cmd == 0) {
                new9 = (BYTE)(data & 0x3Fu);
            } else if (cmd == 3) {
                // Force Hardware Reset: MIE, Status High/Low and DLC take the
                // values written with the command; software INTACK is cleared.
                new9 = (BYTE)(data & 0x1Fu);
            } else {
                // Channel reset: preserve the control bits, clear software INTACK.
                new9 = (BYTE)((old & 0x3Fu) & ~SCC_WR9_SIACK);
            }

            s->r[0].w[SCC_WR9] = new9;
            s->r[1].w[SCC_WR9] = new9;

            if (cmd == 1)
                scc_reset_channel(s, 1, false);
            else if (cmd == 2)
                scc_reset_channel(s, 0, false);
            else if (cmd == 3) {
                scc_reset_channel(s, 0, true);
                scc_reset_channel(s, 1, true);
            }
            break;
        }

        case SCC_WR10:
#ifdef DEBUG_SERIAL
            fprintf(stderr, "WR10%c (%s) <- %02X\n", 65+chan, s->name, data);
#endif
            ch->w[SCC_WR10] = data;
            break;

        case SCC_WR11:
#ifdef DEBUG_SERIAL
            fprintf(stderr, "WR11%c (%s) <- %02X\n", 65+chan, s->name, data);
#endif
            ch->w[SCC_WR11] = data;
            break;

        case SCC_WR12:
#ifdef DEBUG_SERIAL
            fprintf(stderr, "WR12%c (%s) <- %02X\n", 65+chan, s->name, data);
#endif
            ch->w[SCC_WR12] = data;
            break;

        case SCC_WR13:
#ifdef DEBUG_SERIAL
            fprintf(stderr, "WR13%c (%s) <- %02X\n", 65+chan, s->name, data);
#endif
            ch->w[SCC_WR13] = data;
            break;

        case SCC_WR14:
#ifdef DEBUG_SERIAL
            fprintf(stderr, "WR14%c (%s) <- %02X\n", 65+chan, s->name, data);
#endif
            ch->w[SCC_WR14] = data;
            break;

        case SCC_WR15:
#ifdef DEBUG_SERIAL
            fprintf(stderr, "WR15%c (%s) <- %02X\n", 65+chan, s->name, data);
#endif
            ch->w[SCC_WR15] = data;
            break;

        default:
            break;
    }

    // A control access resets the pointer, except the WR0 write itself,
    // which programs the pointer for the next access.
    if (reg != SCC_WR0)
        s->rp = 0;
}

// ---------------------------------------------------------------------------
// Register read path
// ---------------------------------------------------------------------------

// Value of RR2 without side effect (also used for RR6, image of RR2).
// Channel A : WR2 unmodified.  Channel B : WR2 modified with the status of the
// highest priority interrupt, INDEPENDENTLY of VIS (manual 5.3.3, 2.4.6.1);
// if an IUS is set the status of that source is kept until Reset Highest IUS;
// if nothing is pending the status is 011 (V3..V1) / 110 (V6..V4).
static BYTE scc_rr2_value(SERIAL *s, int chan)
{
    BYTE vec = s->r[0].w[SCC_WR2];
    BYTE status = 3u;
    int src;

    if (chan == 0)
        return vec;

    scc_rx_refresh(s);
    src = scc_highest_set(s->ius & 0x3Fu);
    if (src < 0)
        src = scc_highest_pending(s, true);
    if (src >= 0)
        status = scc_status_for_source(s, src);

    return scc_modify_vector(vec, status, (s->r[0].w[SCC_WR9] & SCC_WR9_SHSL) != 0);
}

static BYTE scc_read_rr2(SERIAL *s, int chan)
{
    BYTE vec = scc_rr2_value(s, chan);

    // Software interrupt acknowledge (WR9 D5) : reading RR2 performs an
    // internal INTACK : IUS set for the highest priority pending source,
    // /INT released (VIS and NV ignored in this case).
    if (s->r[0].w[SCC_WR9] & SCC_WR9_SIACK) {
        int src = scc_highest_pending(s, true);
        if (src >= 0)
            s->ius |= (BYTE)(1u << src);
    }

    scc_update_irq(s);
    return vec;
}

static BYTE scc_read_register(SERIAL *s, int chan, int reg) {
    Z8530 *ch = &s->r[chan];
    bool ext_read = (ch->w7p & SCC_WR7P_EXT_READ) != 0;
    BYTE res = 0xFF;
        
    switch (reg) {
        case SCC_WR0:
            res = scc_rr0(ch);
#ifdef DEBUG_SERIAL
            if (ch->r_last[SCC_WR0] != res) {
                fprintf(stderr,"RR0%c (%s) -> %02X\n", chan+65, s->name, res);
                ch->r_last[SCC_WR0] = res;
            }
#endif
            break;
        case SCC_WR1:
            res = scc_rr1(ch);
#ifdef DEBUG_SERIAL
            if (ch->r_last[SCC_WR1] != res) {
                fprintf(stderr,"RR1%c (%s) -> %02X\n", chan+65, s->name, res);
                ch->r_last[SCC_WR1] = res;
            }
#endif
            break;
        case SCC_WR2:
            res = scc_read_rr2(s, chan);
#ifdef DEBUG_SERIAL
            fprintf(stderr,"RR2%c (%s) -> %02X\n", chan+65, s->name, res);
#endif
            break;
        case SCC_WR3:
            scc_rx_refresh(s);
            res = (chan == 0) ? scc_ip_all(s) : 0x00;
#ifdef DEBUG_SERIAL
            fprintf(stderr,"RR3%c (%s) -> %02X\n", chan+65, s->name, res);
#endif
            break;
        case SCC_WR4:
            res = ext_read ? ch->w[SCC_WR4] : scc_rr0(ch);
#ifdef DEBUG_SERIAL
            fprintf(stderr,"RR4%c (%s) -> %02X\n", chan+65, s->name, res);
#endif
            break;
        case SCC_WR5:
            res = ext_read ? ch->w[SCC_WR5] : scc_rr1(ch);
#ifdef DEBUG_SERIAL
            fprintf(stderr,"RR4%c (%s) -> %02X\n", chan+65, s->name, res);
#endif
            break;
        case SCC_WR6:
            // SDLC status FIFO is not implemented; RR6 is an RR2 image
            // (modified vector on channel B), without acknowledge side effect.
            res = scc_rr2_value(s, chan);
#ifdef DEBUG_SERIAL
            fprintf(stderr,"RR6%c (%s) -> %02X\n", chan+65, s->name, res);
#endif
            break;
        case SCC_WR7:
            // SDLC status FIFO is not implemented; RR7 is an RR3 image.
            scc_rx_refresh(s);
            res = (chan == 0) ? scc_ip_all(s) : 0x00;
#ifdef DEBUG_SERIAL
            fprintf(stderr,"RR6%c (%s) -> %02X\n", chan+65, s->name, res);
#endif
            break;
        case SCC_WR8: {
            BYTE data = 0;
            scc_serial_get(ch, &data);
            scc_update_irq(s);
            res = data;
#ifdef DEBUG_SERIAL
            fprintf(stderr,"RR8%c (%s) -> %02X\n", chan+65, s->name, res);
#endif
            break;
        }
        case SCC_WR9:
            res = ext_read ? ch->w[SCC_WR3] : ch->w[SCC_WR13];
#ifdef DEBUG_SERIAL
            fprintf(stderr,"RR9%c (%s) -> %02X\n", chan+65, s->name, res);
#endif
            break;
        case SCC_WR10:
            res = 0x00;                     // no DPLL/loop status in this model
#ifdef DEBUG_SERIAL
            fprintf(stderr,"RR10%c (%s) -> %02X\n", chan+65, s->name, res);
#endif
            break;
        case SCC_WR11:
            res = ext_read ? ch->w[SCC_WR10] : scc_rr15(ch);
#ifdef DEBUG_SERIAL
            fprintf(stderr,"RR11%c (%s) -> %02X\n", chan+65, s->name, res);
#endif
            break;
        case SCC_WR12:
            res = ch->w[SCC_WR12];
#ifdef DEBUG_SERIAL
            fprintf(stderr,"RR12%c (%s) -> %02X\n", chan+65, s->name, res);
#endif
            break;
        case SCC_WR13:
            res = ch->w[SCC_WR13];
#ifdef DEBUG_SERIAL
            fprintf(stderr,"RR13%c (%s) -> %02X\n", chan+65, s->name, res);
#endif
            break;
        case SCC_WR14:
            res = ext_read ? ch->w7p : 0x00;
#ifdef DEBUG_SERIAL
            fprintf(stderr,"RR14%c (%s) -> %02X\n", chan+65, s->name, res);
#endif
            break;
        case SCC_WR15:
            res = scc_rr15(ch);
#ifdef DEBUG_SERIAL
            fprintf(stderr,"RR15%c (%s) -> %02X\n", chan+65, s->name, res);
#endif
            break;
        default:
            res = 0x00;
    }
    return res;
}

static BYTE scc_read_control(SERIAL *s, int chan)
{
    BYTE data = scc_read_register(s, chan, s->rp);
    s->rp = 0;
    return data;
}

// debugger (debugger.c): value of a read register without any side effect: no software
// interrupt acknowledge (RR2), no IP refresh (RR3, RR7: last computed image), no FIFO read
// (RR8: oldest character, *valid false if the FIFO is empty), register pointer unchanged
BYTE Serial_Peek(SERIAL *s, int chan, int reg, bool *valid) {
    Z8530 *ch = &s->r[chan & 1];
    *valid = true;
    switch (reg & 15) {
        case SCC_WR2:
        case SCC_WR6:
            return scc_rr2_value(s, chan & 1);
        case SCC_WR3:
        case SCC_WR7:
            return ((chan & 1) == 0) ? scc_ip_all(s) : 0x00;
        case SCC_WR8:
            if (ch->rx_count == 0) {
                *valid = false;
                return 0x00;
            }
            return ch->rx_fifo[ch->rx_tail];
        default:                            // pure reads (status images, WR copies)
            return scc_read_register(s, chan & 1, reg & 15);
    }
}

// ---------------------------------------------------------------------------
// Public bus interface
// ---------------------------------------------------------------------------

void Serial_Init(SERIAL *s, TERMINAL *termA, TERMINAL *termB, char *name) {
    int i;

    memset(s, 0, sizeof(*s));
    s->mask = 0x3F;                      // all six interrupt sources
    s->r[0].terminal = termA;            // channel A
    s->r[1].terminal = termB;            // channel B

    for (i = 0; i < 2; i++)
        scc_reset_channel(s, i, true);

    s->rp = 0;
    s->vect = 0;
    s->ius = 0;
    s->irq_line = false;
    strncpy(s->name, name, sizeof(s->name) - 1);
    s->name[sizeof(s->name) - 1] = 0;

    // Shared line : this chip no longer requests ; the other chip may still do.
    scc_shared_level = -1;                  // force Io_Int with the real OR of both chips
    scc_drive_shared_line();
    scc_kick();
}

void Serial_Write(SERIAL *s, int reg, BYTE data)
{
    int chan;

    switch (reg) {
    case 0:                              // channel B control
        chan = 1;
        scc_write_control(s, chan, s->rp, data);
        break;
    case 1:                              // channel B data
        scc_write_data(&s->r[1], data);
        break;
    case 2:                              // channel A control
        chan = 0;
        scc_write_control(s, chan, s->rp, data);
        break;
    case 3:                              // channel A data
        scc_write_data(&s->r[0], data);
        break;
    default:
        return;
    }

    scc_update_irq(s);
    scc_kick();                          // a transmission or a receiver may start
}

BYTE Serial_Read(SERIAL *s, int reg)
{
    switch (reg) {
    case 0:                              // channel B control
        return scc_read_control(s, 1);
    case 1: {                            // channel B data
        BYTE data = 0;
        scc_serial_get(&s->r[1], &data);
        scc_update_irq(s);
        scc_kick();                      // FIFO emptied: the next character may come
#ifdef DEBUG_SERIAL
        fprintf(stderr, "%s channel B data %02X\n", s->name, data);
#endif
        return data;
    }
    case 2:                              // channel A control
        return scc_read_control(s, 0);
    case 3: {                            // channel A data
        BYTE data = 0;
        scc_serial_get(&s->r[0], &data);
        scc_update_irq(s);
        scc_kick();                      // FIFO emptied: the next character may come
#ifdef DEBUG_SERIAL
        fprintf(stderr, "%s channel A data %02X\n", s->name, data);
#endif
        return data;
    }
    default:
        return 0xFF;
    }
}

// ---------------------------------------------------------------------------
// Terminal receive injection
// ---------------------------------------------------------------------------

void Serial_Receive(SERIAL *s, int chan, BYTE data)
{
    if (!scc_valid_chan(chan))
        return;

    scc_receive(&s->r[chan], data);
    scc_update_irq(s);
    scc_kick();
}

// ---------------------------------------------------------------------------
// Interrupt presentation
// ---------------------------------------------------------------------------

// The two Z85C30 of the MVME147 share ONE interrupt input of the PCC
// (open-drain /INT lines, wired-OR).  Each chip only computes its own /INT
// (s->irq_line); the level presented to Io_Int(IO_INT_SERIAL) is computed
// here, in one place, from BOTH chips.
static int scc_shared_level = -1;           // last level given to Io_Int, -1 = unknown

static uint64_t last_i = 0;
static void scc_drive_shared_line(void)
{
    SERIAL *s1 = &System.Io.Serial1;
    SERIAL *s2 = &System.Io.Serial2;
    bool any = s1->irq_line || s2->irq_line;

    // Vector placed on the bus by the SCC if the PCC does not supply it
    // (PCC serial ctrl bit 4 = 0) : chip 1 assumed first in the daisy chain.
    if (s1->irq_line)
        System.Io.Serials_vector = s1->vect;
    else if (s2->irq_line)
        System.Io.Serials_vector = s2->vect;
    else
        System.Io.Serials_vector = 0x00;

    if ((int)any != scc_shared_level) {
        scc_shared_level = any;
        Io_Int(IO_INT_SERIAL, any);
#ifdef DEBUG_SERIAL_IRQ
        fprintf(stderr, "SCC shared IRQ line -> %d  [%s line=%d RR3=%02X] [%s line=%d RR3=%02X] vec=%02X cyc=%llu delta=%llu\n",
                any, s1->name, s1->irq_line, scc_ip_all(s1), s2->name, s2->irq_line, scc_ip_all(s2),
                System.Io.Serials_vector, System.cycles, System.cycles - last_i);
        last_i = System.cycles;
#endif
    }
}

// Recompute the /INT of one chip, then the shared line.
static void scc_update_irq(SERIAL *s)
{
    int src;
    BYTE vec;
    bool level;

    scc_rx_refresh(s);

    src = scc_highest_pending(s, true);
    vec = s->r[0].w[SCC_WR2];

    // Vector on the bus during a hardware INTACK : status included only if
    // VIS = 1 (manual 5.2.12 bit 0).  (RR2B is handled by scc_rr2_value.)
    if (src >= 0 && (s->r[0].w[SCC_WR9] & SCC_WR9_VIS))
        vec = scc_modify_vector(vec, scc_status_for_source(s, src),
                                (s->r[0].w[SCC_WR9] & SCC_WR9_SHSL) != 0);

    s->vect = vec;
    level = (src >= 0) && ((s->r[0].w[SCC_WR9] & SCC_WR9_MIE) != 0);
    s->irq_line = level;

    scc_drive_shared_line();
}

// ---------------------------------------------------------------------------
// Periodic channel service
// ---------------------------------------------------------------------------

// s72: called by the emulation loop when System.cycles reaches System.Io.Serials_next.
// Every channel is served at each call (before s72: one channel per call, every 1000
// cycles, so each channel was seen every 4000 cycles and character times were rounded up
// to that period); then the next event of the four channels is computed: end of the
// character being sent, arrival of the next received character, or the next look at an
// empty terminal input queue (about 1 ms of guest time). The interrupt state of a chip is
// recomputed only when one of its channels changed (register accesses do it themselves).
static bool scc_busy = false;               // a channel was transmitting or receiving at the last service

// emulation thread: is a serial channel transmitting or receiving? (turbo: not idle time,
// see system.c). Receiving: a character in the FIFO or one arriving (s73: a paste into vi
// at nominal speed lost characters in the guest). s78: an unread FIFO counts only when the
// receive interrupt is enabled (WR1 mode != 00): a guest that never reads the channel
// (Linux has no SCC tty driver, 147Bug polls) kept turbo "busy" forever with one stray
// character, the slices ran back to back and the guest clock ran ~10x too fast.
bool Serials_Busy(void)
{
    return scc_busy;
}

void Serials_Do(void)
{
    SERIAL *chips[2] = { &System.Io.Serial1, &System.Io.Serial2 };
    QWORD now  = (QWORD)System.cycles;
    QWORD next = ~(QWORD)0;
    QWORD poll = System_FreqEff() / 1000u;      // empty input queue: look again after ~1 ms
    bool  busy = false;
    if (poll < 1000u)
        poll = 1000u;

    for (int k = 0; k < 2; k++) {
        SERIAL *ser = chips[k];
        bool changed = false;
        for (int chan = 0; chan < 2; chan++) {
            changed |= scc_service_tx(&ser->r[chan], now, &next);
            changed |= scc_service_rx(&ser->r[chan], now, poll, &next);
            const Z8530 *ch = &ser->r[chan];
            bool rx_ie = (ch->w[SCC_WR1] & SCC_WR1_RX_MODE_MASK) != 0;
            busy |= ch->tx_shift_busy || ch->tx_full || (rx_ie && ch->rx_count != 0) ||
                    (now < ch->rx_next);
        }
        if (changed)
            scc_update_irq(ser);
    }
    System.Io.Serials_next = next;
    scc_busy = busy;
}

// s94: snapshot (the registers are in the SERIAL structures)
void Serials_Snapshot(SNAP *s) {
    struct { int level; int busy; } v = { scc_shared_level, scc_busy };
    Snapshot_Data(s, "SCC", &v, sizeof(v));
    if (Snapshot_Mode(s) == SNAP_LOAD) { scc_shared_level = v.level; scc_busy = v.busy != 0; }
}
