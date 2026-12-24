//
//  lance.c
//  Mvme147
//
//  Created by Olivier De Smet on 22/11/2026. & Claude
//
//  AMD Am7990 LANCE, based on the MAME model (am7990.cpp), adapted to the 7990
//  (appendix B of the Am79C90 datasheet) and to the MVME147 wiring:
//   - RDP register at FFFE1800, RAP at FFFE1802 (16 bits), repeated up to FFFE1FFF
//   - interrupt -> PCC 0x28 (IO_INT_LANCE, vector base|4)
//   - the LANCE is local bus master: 24-bit addresses, A24/A25 given
//     by bits LANA24/LANA25 (6,7) of PCC register 0x2B
//   - NetBSD programs CSR3 = BSWP (Motorola byte order)
//

#include <string.h>

#include "system.h"
#include "snapshot.h"
#include "net.h"

#include <zlib.h>

static AM7990 *lance;

// #define LANCE_C                          // emulate an Am79C90 instead of an Am7990

// #define DEBUG_LANCE_REGS
// #define DEBUG_LANCE_CMD
// #define DEBUG_LANCE_ETH
// #define DEBUG_LANCE_DMA
// #define DEBUG_LANCE_TIMER
// #define DEBUG_LANCE_DUMP

#define CSR0_ANY_INTR (CSR0_BABL | CSR0_MISS | CSR0_MERR | CSR0_RINT | CSR0_TINT | CSR0_IDON)
#define CSR0_ANY_ERR  (CSR0_BABL | CSR0_CERR | CSR0_MISS | CSR0_MERR)
#define CSR0_W1C      (CSR0_BABL | CSR0_CERR | CSR0_MISS | CSR0_MERR | CSR0_RINT | CSR0_TINT | CSR0_IDON)

#define TMD1_HADR    0x00ff // high order address
#define TMD1_ENP     0x0100 // end of packet
#define TMD1_STP     0x0200 // start of packet
#define TMD1_DEF     0x0400 // deferred
#define TMD1_ONE     0x0800 // one retry
#define TMD1_MORE    0x1000 // more than one retry
#define TMD1_ADD_FCS 0x2000 // append fcs (C-LANCE only)
#define TMD1_ERR     0x4000 // error
#define TMD1_OWN     0x8000 // owned by lance

#define TMD3_TDR   0x03ff // time domain reflectometry
#define TMD3_RTRY  0x0400 // retry error
#define TMD3_LCAR  0x0800 // loss of carrier
#define TMD3_LCOL  0x1000 // late collision
#define TMD3_RES   0x2000
#define TMD3_UFLO  0x4000 // underflow error
#define TMD3_BUFF  0x8000 // buffer error

#define RMD1_HADR  0x00ff // high order address
#define RMD1_ENP   0x0100 // end of packet
#define RMD1_STP   0x0200 // start of packet
#define RMD1_BUFF  0x0400 // buffer error
#define RMD1_CRC   0x0800 // crc error
#define RMD1_OFLO  0x1000 // overflow error
#define RMD1_FRAM  0x2000 // framing error
#define RMD1_ERR   0x4000 // error
#define RMD1_OWN   0x8000 // owned by lance

#define RMD3_MCNT  0x0fff // message byte count

static const DWORD FCS_RESIDUE = 0xdebb20e3;

static const DWORD INIT_ADDR_MASK = 0xfffffe;
static const DWORD RING_ADDR_MASK = 0xfffff8;

static const BYTE ETH_BROADCAST[] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };

#define MIN(a,b) (((a)<(b))?(a):(b))

//
// Time: the PCC provides cycles160k = CPU cycles for 6.25 us.
// 10 Mbit/s -> 0.8 us per byte ~ cycles160k / 8.
// Transmit ring polled every 1.6 ms = 256 x 6.25 us.
//
static SDWORD byte_cycles(int len) {
    SDWORD c = (SDWORD)((len * System.Io.Pcc.cycles160k) / 8);
    return c > 0 ? c : 1;
}
#define TX_POLL_PERIOD ((SDWORD)(256 * System.Io.Pcc.cycles160k))

//
// Polling of the host network engine: ~ every emulated ms
//
#define NET_POLL_PERIOD ((SDWORD)(160 * System.Io.Pcc.cycles160k))
static SDWORD net_poll_timer = 0;

//
// Deferred service (step 1).
// s88: Io_Sync() / Io_Service() (io.c) add the elapsed cycles to lance->acc; Io_Service()
// only calls Lance_DoTimers() when acc reaches lance->budget, i.e. the nearest
// deadline: network poll, end of transmit, end of receive,
// transmit ring poll.  Same behaviour as calling it on
// every instruction, without the cost.
//
static void lance_rebudget(void) {
    SDWORD b = net_poll_timer;
    if (lance->timer_send > 0 && lance->timer_send < b) b = lance->timer_send;
    if (lance->timer_recv > 0 && lance->timer_recv < b) b = lance->timer_recv;
    if (lance->timer_poll > 0 && lance->timer_poll < b) b = lance->timer_poll;
    lance->budget = (b > 0) ? b : 1;
}

// Catch-up before a CPU access that may change the timers: the accumulated
// cycles are removed from the active timers.  Since acc < budget, no
// deadline is reached here (the floor at 1 is only a safety net).
static void lance_catch_up(void) {
    SDWORD a = lance->acc;
    if (a <= 0) return;
    lance->acc = 0;
    net_poll_timer -= a;
    if (net_poll_timer < 1) net_poll_timer = 1;
    if (lance->timer_send > 0) { lance->timer_send -= a; if (lance->timer_send < 1) lance->timer_send = 1; }
    if (lance->timer_recv > 0) { lance->timer_recv -= a; if (lance->timer_recv < 1) lance->timer_recv = 1; }
    if (lance->timer_poll > 0) { lance->timer_poll -= a; if (lance->timer_poll < 1) lance->timer_poll = 1; }
}

//################
//#
//#    Board memory access (LANCE as local bus master)
//#
//################

static DWORD card_phys(DWORD addr) {
    return ((DWORD)System.Io.Pcc.r.slave_base_adr.lana245 << 24) | (addr & 0x00FFFFFF);
}

static BYTE card_rd8(DWORD addr) {
    BYTE *ptr = GetPtrMEM30NOMMU(card_phys(addr));
    if (ptr == NULL) {
        lance->dma_error = true;
        return 0xFF;
    }
    return *ptr;
}

static void card_wr8(DWORD addr, BYTE data) {
    DWORD phys = card_phys(addr);
    BYTE *ptr = GetPtrMEM30NOMMU(phys);
    if ((ptr == NULL) || RomPtrMEM30NOMMU(phys)) {
        lance->dma_error = true;
        return;
    }
    *ptr = data;
}

// descriptors and initialisation block: 16-bit words, most significant byte at
// the even address (68000 bus), independent of BSWP
static WORD dma_in_w(DWORD addr) {
    addr &= ~1;
    WORD w = (WORD)((card_rd8(addr) << 8) | card_rd8(addr + 1));
#ifdef DEBUG_LANCE_DMA
    fprintf(stderr, "LANCE DMA rd %06X -> %04X\n", addr, w);
#endif
    return w;
}

static void dma_out_w(DWORD addr, WORD data) {
    addr &= ~1;
#ifdef DEBUG_LANCE_DMA
    fprintf(stderr, "LANCE DMA wr %06X <- %04X\n", addr, data);
#endif
    card_wr8(addr, (BYTE)(data >> 8));
    card_wr8(addr + 1, (BYTE)data);
}

// data buffers: byte by byte.
// BSWP = 1: byte n of the buffer is at address n (Motorola order).
// BSWP = 0: the even-address byte goes on DAL7-0; seen from a 68000 bus
//            the bytes of each word are swapped.
static DWORD data_addr(DWORD addr) {
    return (lance->csr[3] & CSR3_BSWP) ? addr : (addr ^ 1);
}

static void am7990_dma_in(DWORD address, BYTE *buf, int length) {
    for (int i = 0; i < length; i++) {
        buf[i] = card_rd8(data_addr(address + i));
    }
}

static void am7990_dma_out(DWORD address, const BYTE *buf, int length) {
    for (int i = 0; i < length; i++) {
        card_wr8(data_addr(address + i), buf[i]);
    }
}

//################
//#
//#    Am7990
//#
//################

static void am7990_update_interrupts(void);
static void am7990_reset(void);
static int  am7990_receive(const BYTE *buf, int length);
static bool am7990_address_filter(const BYTE *buf);
static void am7990_transmit(void);
static void am7990_send_complete_cb(int result);
static void am7990_initialize(void);
static void am7990_transmit_poll(void);
static void am7990_recv_complete_cb(int result);

static void am7990_dump_bytes(const BYTE *buf, int length) {
#ifdef DEBUG_LANCE_DUMP
    for (int i = 0; i < length; i++) {
        fprintf(stderr, "%02x%c", buf[i], ((i & 15) == 15) ? '\n' : ' ');
    }
    fprintf(stderr, "\n");
#else
    (void)buf; (void)length;
#endif
}

// recompute ERR and INTR, then the interrupt line
static void am7990_update_csr0(void) {
    if (lance->csr[0] & CSR0_ANY_ERR)  lance->csr[0] |= CSR0_ERR;  else lance->csr[0] &= ~CSR0_ERR;
    if (lance->csr[0] & CSR0_ANY_INTR) lance->csr[0] |= CSR0_INTR; else lance->csr[0] &= ~CSR0_INTR;
    am7990_update_interrupts();
}

// INTR (active-low pin) = INTR && INEA
static void am7990_update_interrupts(void) {
    bool state = (lance->csr[0] & CSR0_INTR) && (lance->csr[0] & CSR0_INEA);
    if (state != lance->intr_out_state) {
        lance->intr_out_state = state;
        Io_Int(IO_INT_LANCE, state);
    }
}

// memory error during a DMA operation: MERR, transmitter and receiver turned off
static bool am7990_check_merr(void) {
    if (!lance->dma_error) return false;
    lance->dma_error = false;
    fprintf(stderr, "LANCE memory error (DMA hors RAM)\n");
    lance->csr[0] |= CSR0_MERR;
    lance->csr[0] &= ~(CSR0_TXON | CSR0_RXON);
    am7990_update_csr0();
    return true;
}

// STOP or hardware reset. On the 7990 STOP clears all other bits of
// CSR0 even if STOP was already 1, and CSR1/CSR2 are not kept
// (appendix B, items 12 and 15).
static void am7990_reset(void) {
    lance->rap = 0;
    lance->csr[0] = CSR0_STOP;
#ifdef LANCE_C
#else
    lance->csr[1] = 0;
    lance->csr[2] = 0;
#endif
    lance->csr[3] = 0;

    lance->mode = 0;
    lance->lb_length = 0;
    lance->idon = false;
    lance->dma_error = false;
    lance->timer_poll = 0;
    lance->timer_send = 0;
    lance->timer_recv = 0;
    am7990_update_interrupts();
}

// buffer length: 12-bit two's complement, 0 means 4096 (7990: the
// 4 most significant bits are ignored, appendix B items 6 and 18)
static int am7990_get_buf_length(WORD data) {
    int n = (-(int)data) & 0x0FFF;
    return n ? n : 4096;
}

static DWORD rx_ring_address(BYTE pos) {
    return (lance->rx_ring_base + ((DWORD)pos << 3)) & RING_ADDR_MASK;
}
static DWORD tx_ring_address(BYTE pos) {
    return (lance->tx_ring_base + ((DWORD)pos << 3)) & RING_ADDR_MASK;
}

static void am7990_initialize(void) {
    DWORD init_addr = (((DWORD)(lance->csr[2]) << 16) | lance->csr[1]) & INIT_ADDR_MASK;
    WORD init_block[12];

    for (int i = 0; i < 12; i++) {
        init_block[i] = dma_in_w(init_addr + i * 2);
    }
    if (am7990_check_merr()) {
        return;
    }
    lance->mode = init_block[0];
    lance->promisc = (lance->mode & MODE_PROM) != 0;

    lance->physical_addr[0] = (BYTE)init_block[1];
    lance->physical_addr[1] = (BYTE)(init_block[1] >> 8);
    lance->physical_addr[2] = (BYTE)init_block[2];
    lance->physical_addr[3] = (BYTE)(init_block[2] >> 8);
    lance->physical_addr[4] = (BYTE)init_block[3];
    lance->physical_addr[5] = (BYTE)(init_block[3] >> 8);
    memcpy(lance->mac, lance->physical_addr, 6);

    lance->logical_addr_filter = ((QWORD)init_block[7] << 48) | ((QWORD)init_block[6] << 32) | ((QWORD)init_block[5] << 16) | (QWORD)init_block[4];

    lance->rx_ring_base = (((DWORD)(init_block[9] & 0xFF) << 16) | init_block[8]) & RING_ADDR_MASK;
    lance->tx_ring_base = (((DWORD)(init_block[11] & 0xFF) << 16) | init_block[10]) & RING_ADDR_MASK;
    lance->rx_ring_mask = (BYTE)((1 << ((init_block[9] >> 13) & 7)) - 1);
    lance->tx_ring_mask = (BYTE)((1 << ((init_block[11] >> 13) & 7)) - 1);

    lance->tx_ring_pos = 0;
    lance->rx_ring_pos = 0;
#ifdef DEBUG_LANCE_CMD
    fprintf(stderr, "LANCE INIT block %06X mode %04X mac %02x:%02x:%02x:%02x:%02x:%02x ladrf %016llx\n",
        init_addr, lance->mode,
        lance->physical_addr[0], lance->physical_addr[1], lance->physical_addr[2],
        lance->physical_addr[3], lance->physical_addr[4], lance->physical_addr[5],
        (unsigned long long)lance->logical_addr_filter);
    fprintf(stderr, "LANCE rx ring %06X x%d  tx ring %06X x%d\n",
        lance->rx_ring_base, lance->rx_ring_mask + 1, lance->tx_ring_base, lance->tx_ring_mask + 1);
#endif
    lance->csr[0] |= CSR0_IDON | CSR0_INIT;
    lance->csr[0] &= ~CSR0_STOP;
    lance->idon = true;
}

static bool am7990_address_filter(const BYTE *buf) {
    if (lance->mode & MODE_PROM) {
        return true;
    }
    if (buf[0] & 1) {
        if (!memcmp(ETH_BROADCAST, buf, 6)) {
            return true;
        }
        // multicast: 6 most significant bits of the "little endian" CRC without
        // final complement (= ~crc32 of zlib), bit n of the 64-bit filter
        // (LADRF[15:0] = word 4 of the initialisation block)
        DWORD const crc = ~(DWORD)crc32(0, buf, 6);
        if (lance->logical_addr_filter & (1ULL << (crc >> 26))) {
            return true;
        }
    } else {
        if (!memcmp(lance->physical_addr, buf, 6)) {
            return true;
        }
    }
    return false;
}

// frame with FCS; returns the length written, -1 if ignored, -2 if no buffer
static int am7990_receive(const BYTE *buf, int length) {
    if (!(lance->csr[0] & CSR0_RXON)) {
#ifdef DEBUG_LANCE_ETH
        fprintf(stderr, "LANCE receive disabled, packet discarded\n");
#endif
        return -1;
    }
    if (!am7990_address_filter(buf)) {
        return -1;
    }
#ifdef DEBUG_LANCE_ETH
    fprintf(stderr, "LANCE receive packet length %d\n", length);
#endif
    am7990_dump_bytes(buf, length);

    DWORD ring_address = rx_ring_address(lance->rx_ring_pos);
    lance->rx_md[1] = dma_in_w(ring_address | 2);
    if (lance->dma_error) return -3;

    if (!(lance->rx_md[1] & RMD1_OWN)) {
        return -2;
    }
    lance->rx_md[1] |= RMD1_STP;

    int offset = 0;
    while (offset < length) {
        lance->rx_md[0] = dma_in_w(ring_address | 0);
        lance->rx_md[2] = dma_in_w(ring_address | 4);

        DWORD const rx_buf_address = ((DWORD)(lance->rx_md[1] & RMD1_HADR) << 16) | lance->rx_md[0];
        int const rx_buf_length = am7990_get_buf_length(lance->rx_md[2]);

        int const count = MIN(length - offset, rx_buf_length);
        am7990_dma_out(rx_buf_address, &buf[offset], count);
        offset += count;
#ifdef DEBUG_LANCE_ETH
        fprintf(stderr, "LANCE receive buffer %06X length %d wrote %d\n", rx_buf_address, rx_buf_length, count);
#endif
        lance->rx_md[1] &= ~RMD1_OWN;
        if (lance->dma_error) return -3;

        if (offset < length) {
            BYTE const next_ring_pos = (lance->rx_ring_pos + 1) & lance->rx_ring_mask;
            DWORD const next_ring_address = rx_ring_address(next_ring_pos);
            WORD const next_rmd1 = (next_ring_address != ring_address) ? dma_in_w(next_ring_address | 2) : lance->rx_md[1];

            if (next_rmd1 & RMD1_OWN) {
                dma_out_w(ring_address | 2, lance->rx_md[1]);
                lance->rx_ring_pos = next_ring_pos;
                ring_address = next_ring_address;
                lance->rx_md[1] = next_rmd1;
            } else {
                // no more buffers: overflow (OFLO, no ENP)
                lance->rx_md[1] |= RMD1_ERR | RMD1_OFLO;
                break;
            }
        }
    }

    if (offset == length) {
        // FCS checked, except in loopback with DTCR = 0
        if (!(lance->mode & MODE_LOOP) || (lance->mode & MODE_DTCR)) {
            DWORD const crc = (DWORD)crc32(0, buf, length);
            if (~crc != FCS_RESIDUE) {
#ifdef DEBUG_LANCE_ETH
                fprintf(stderr, "LANCE receive incorrect fcs 0x%08x\n", ~crc);
#endif
                lance->rx_md[1] |= RMD1_ERR | RMD1_CRC;
            }
        }
        lance->rx_md[1] |= RMD1_ENP;
    }
    return offset;
}

static void am7990_recv_complete_cb(int result) {
    switch (result) {
        case -3:    // memory error
            am7990_check_merr();
            return;
        case -2:    // no buffer: packet lost
            lance->csr[0] |= CSR0_MISS;
            am7990_update_csr0();
            return;
        case -1:    // ignored or filtered
            return;
        default: {
            DWORD const ring_address = rx_ring_address(lance->rx_ring_pos);
#ifdef DEBUG_LANCE_ETH
            fprintf(stderr, "LANCE receive complete rmd1 0x%04x rmd3 %d\n", lance->rx_md[1], result & RMD3_MCNT);
#endif
            dma_out_w(ring_address | 6, (WORD)(result & RMD3_MCNT));
            dma_out_w(ring_address | 2, lance->rx_md[1]);       // OWN returned last
            lance->rx_ring_pos = (lance->rx_ring_pos + 1) & lance->rx_ring_mask;
            lance->rx_frames++;
            if (am7990_check_merr()) return;
            break;
        }
    }
    lance->csr[0] |= CSR0_RINT;
    am7990_update_csr0();
}

static void am7990_transmit_poll(void) {
    if (lance->csr[0] & CSR0_TXON) {
        lance->csr[0] &= ~CSR0_TDMD;
        DWORD const ring_address = tx_ring_address(lance->tx_ring_pos);
        lance->tx_md[1] = dma_in_w(ring_address | 2);
        if (am7990_check_merr()) return;

        if (lance->tx_md[1] & TMD1_OWN) {
            if (!(lance->tx_md[1] & TMD1_STP)) {
                // descriptor without STP: returned and ignored
                dma_out_w(ring_address | 2, lance->tx_md[1] & ~TMD1_OWN);
                lance->tx_ring_pos = (lance->tx_ring_pos + 1) & lance->tx_ring_mask;
            } else {
                am7990_transmit();
                return;
            }
        }
    }
    // receive pending loopback data
    if (lance->lb_length && (lance->mode & MODE_LOOP)) {
#ifdef DEBUG_LANCE_ETH
        fprintf(stderr, "LANCE receive loopback packet length %d\n", lance->lb_length);
#endif
        int const result = am7990_receive(lance->lb_buf, lance->lb_length);
        lance->lb_length = 0;
        am7990_recv_complete_cb(result);
    }
}

// send on the wire: the frame contains the FCS if it was appended
static int emu_send(const BYTE *buf, int len, bool has_fcs) {
    int result = len;
    lance->tx_frames++;
    if (Net_Send(buf, has_fcs ? len - 4 : len) <= 0) {
        result = 0;                                     // loss of carrier
    }
    lance->timer_send = byte_cycles(len + 8 + 12);     // preamble + IFG
    lance->timer_send_result = result;
    return result;
}

static void am7990_transmit(void) {
    // stop polling while transmitting
    lance->timer_poll = 0;

    bool append_fcs = !(lance->mode & MODE_DTCR);
#ifdef LANCE_C
    append_fcs = append_fcs || (lance->tx_md[1] & TMD1_ADD_FCS);
#else
    lance->tx_md[1] &= ~TMD1_ADD_FCS;     // reserved, written back as 0 by the 7990
#endif

    DWORD ring_address = tx_ring_address(lance->tx_ring_pos);
    static BYTE buf[4096 * 2 + 8];
    int length = 0;

    while (true) {
        lance->tx_md[0] = dma_in_w(ring_address | 0);
        lance->tx_md[2] = dma_in_w(ring_address | 4);
        lance->tx_md[3] = 0;

        DWORD const tx_buf_address = ((DWORD)(lance->tx_md[1] & TMD1_HADR) << 16) | lance->tx_md[0];
        int tx_buf_length = am7990_get_buf_length(lance->tx_md[2]);
#ifdef DEBUG_LANCE_ETH
        fprintf(stderr, "LANCE transmit buffer %06X length %d%s%s\n", tx_buf_address, tx_buf_length,
            lance->tx_md[1] & TMD1_STP ? " STP" : "", lance->tx_md[1] & TMD1_ENP ? " ENP" : "");
#endif
        lance->tx_md[1] &= ~TMD1_OWN;

#ifdef LANCE_C
        if ((lance->tx_md[2] & 0xFFFF) == 0) {      // zero-length buffer
            dma_out_w(ring_address | 2, lance->tx_md[1]);
            lance->tx_ring_pos = (lance->tx_ring_pos + 1) & lance->tx_ring_mask;
            lance->timer_poll = TX_POLL_PERIOD;
            return;
        }
#endif
        if (length + tx_buf_length > 4096 * 2) {    // absurd frame: truncate
            tx_buf_length = 4096 * 2 - length;
        }
        am7990_dma_in(tx_buf_address, &buf[length], tx_buf_length);
        length += tx_buf_length;
        if (am7990_check_merr()) return;

        if (!(lance->tx_md[1] & TMD1_ENP)) {
            BYTE const next_ring_pos = (lance->tx_ring_pos + 1) & lance->tx_ring_mask;
            DWORD const next_ring_address = tx_ring_address(next_ring_pos);
            WORD const next_tmd1 = (next_ring_address != ring_address) ? dma_in_w(next_ring_address | 2) : lance->tx_md[1];

            if (next_tmd1 & TMD1_OWN) {
                dma_out_w(ring_address | 2, lance->tx_md[1]);
                lance->tx_ring_pos = next_ring_pos;
                ring_address = next_ring_address;
                lance->tx_md[1] = next_tmd1;
            } else {
                // chain broken: BUFF + UFLO, transmitter turned off
                lance->tx_md[1] |= TMD1_ERR;
                lance->tx_md[3] |= TMD3_BUFF | TMD3_UFLO;
                dma_out_w(ring_address | 6, lance->tx_md[3]);
                dma_out_w(ring_address | 2, lance->tx_md[1]);
                lance->tx_ring_pos = (lance->tx_ring_pos + 1) & lance->tx_ring_mask;
                lance->csr[0] &= ~CSR0_TXON;
                lance->csr[0] |= CSR0_TINT;
                am7990_update_csr0();
                return;
            }
        } else {
            break;
        }
    }

    if (length > 1518) {
        lance->csr[0] |= CSR0_BABL;
    }
    if (append_fcs) {
        DWORD const crc = (DWORD)crc32(0, buf, length);
        buf[length++] = (BYTE)(crc >> 0);
        buf[length++] = (BYTE)(crc >> 8);
        buf[length++] = (BYTE)(crc >> 16);
        buf[length++] = (BYTE)(crc >> 24);
    }
#ifdef DEBUG_LANCE_ETH
    fprintf(stderr, "LANCE transmit packet length %d\n", length);
#endif
    am7990_dump_bytes(buf, length);

    if (lance->mode & MODE_LOOP) {
        if ((lance->mode & MODE_COLL) && (lance->mode & MODE_INTL)) {
            am7990_send_complete_cb(-1);        // forced collision
            return;
        }
        int const fcs_length = append_fcs ? 4 : 0;
        if ((length - fcs_length) < 8 || (length - fcs_length) > 32) {
#ifdef DEBUG_LANCE_ETH
            fprintf(stderr, "LANCE transmit invalid loopback packet length %d\n", length - fcs_length);
#endif
            am7990_send_complete_cb(-2);
            return;
        }
        memcpy(lance->lb_buf, buf, length);
        lance->lb_length = length;

        if (lance->mode & MODE_INTL) {
            // internal loopback: nothing goes out on the wire
            lance->timer_send = byte_cycles(length + 8);
            lance->timer_send_result = length;
            return;
        }
        // external loopback: the frame also goes out on the wire
    }
    emu_send(buf, length, append_fcs);
}

static void am7990_send_complete_cb(int result) {
    DWORD const ring_address = tx_ring_address(lance->tx_ring_pos);

    switch (result) {
        case -2: // invalid loopback frame
            lance->tx_md[1] |= TMD1_ERR;
            break;
        case -1: // forced collision
            lance->tx_md[1] |= TMD1_ERR;
            lance->tx_md[3] |= TMD3_RTRY;
            dma_out_w(ring_address | 6, lance->tx_md[3]);
            break;
        case 0:  // failure (loss of carrier)
            lance->tx_md[1] |= TMD1_ERR;
            lance->tx_md[3] |= TMD3_LCAR;
            dma_out_w(ring_address | 6, lance->tx_md[3]);
            break;
    }
#ifdef DEBUG_LANCE_ETH
    fprintf(stderr, "LANCE transmit complete tmd1 0x%04x tmd3 0x%04x\n", lance->tx_md[1], lance->tx_md[3]);
#endif
    dma_out_w(ring_address | 2, lance->tx_md[1]);
    lance->tx_ring_pos = (lance->tx_ring_pos + 1) & lance->tx_ring_mask;
    if (am7990_check_merr()) return;

    lance->csr[0] |= CSR0_TINT;
    am7990_update_csr0();

    // resume polling (back-to-back transmits: immediately)
    lance->timer_poll = 1;
}

//################
//#
//#    Registers
//#
//################

static WORD am7990_regs_r(WORD offset) {
    if (offset == 0) {
        if (lance->rap && !(lance->csr[0] & CSR0_STOP)) {
            // CSR1-3 are only readable if STOP = 1
#ifdef DEBUG_LANCE_REGS
            fprintf(stderr, "LANCE read csr%d while running\n", lance->rap);
#endif
            return 0xFFFF;
        }
#ifdef DEBUG_LANCE_REGS
        fprintf(stderr, "LANCE read csr%d -> %04X\n", lance->rap, lance->csr[lance->rap]);
#endif
        return lance->csr[lance->rap];
    }
    return lance->rap;
}

static void am7990_regs_w(WORD offset, WORD data) {
    if (offset) {
        lance->rap = data & 3;
#ifdef DEBUG_LANCE_REGS
        fprintf(stderr, "LANCE rap <- %d\n", lance->rap);
#endif
        return;
    }
#ifdef DEBUG_LANCE_REGS
    fprintf(stderr, "LANCE write csr%d <- %04X\n", lance->rap, data);
#endif
    switch (lance->rap) {
        case 0:
            /*
             *   INIT, STRT, STOP, TDMD : write 1 only
             *   TXON, RXON, INTR, ERR  : read only
             *   INEA                   : read/write (7990: not if STOP = 1)
             *   IDON, TINT, RINT, MERR, MISS, CERR, BABL : cleared by writing 1
             */
            if (data & CSR0_STOP) {
#ifdef LANCE_C
                if (!(lance->csr[0] & CSR0_STOP))
#endif
                    am7990_reset();
#ifdef DEBUG_LANCE_CMD
                fprintf(stderr, "LANCE STOP\n");
#endif
                break;
            }

            lance->csr[0] &= ~(data & CSR0_W1C);

            if ((data & CSR0_INIT) && !(lance->csr[0] & CSR0_INIT)) {
                if (lance->csr[0] & CSR0_STOP) {
#ifdef DEBUG_LANCE_CMD
                    fprintf(stderr, "LANCE INIT\n");
#endif
                    am7990_initialize();
                } else {
                    lance->csr[0] |= lance->idon ? CSR0_IDON : CSR0_INIT;
                }
            }

            if ((data & CSR0_STRT) && !(lance->csr[0] & CSR0_STRT)) {
#ifdef DEBUG_LANCE_CMD
                fprintf(stderr, "LANCE START receiver %s transmitter %s\n",
                    (lance->mode & MODE_DRX) ? "OFF" : "ON", (lance->mode & MODE_DTX) ? "OFF" : "ON");
#endif
                lance->csr[0] |= CSR0_STRT;
                lance->csr[0] &= ~CSR0_STOP;
                if (lance->mode & MODE_DRX) lance->csr[0] &= ~CSR0_RXON; else lance->csr[0] |= CSR0_RXON;
                if (lance->mode & MODE_DTX) lance->csr[0] &= ~CSR0_TXON; else lance->csr[0] |= CSR0_TXON;
                lance->timer_poll = 1;              // immediate poll
            }

            if ((data & CSR0_TDMD) && !(lance->csr[0] & CSR0_TDMD)) {
                lance->csr[0] |= CSR0_TDMD;
                if (lance->timer_send == 0) {
                    lance->timer_poll = 1;
                }
            }

#ifdef LANCE_C
#else
            if (!(lance->csr[0] & CSR0_STOP))
#endif
            {
                if (data & CSR0_INEA) lance->csr[0] |= CSR0_INEA; else lance->csr[0] &= ~CSR0_INEA;
            }
            am7990_update_csr0();
            break;

        case 1:     // initialisation block address, bits 15-0 (bit 0 = 0)
            if (lance->csr[0] & CSR0_STOP) lance->csr[1] = data;
            break;
        case 2:     // initialisation block address, bits 23-16
            if (lance->csr[0] & CSR0_STOP) {
#ifdef LANCE_C
                lance->csr[2] = data & 0x00FF;
#else
                lance->csr[2] = data;
#endif
            }
            break;
        case 3:
            if (lance->csr[0] & CSR0_STOP) lance->csr[3] = data & CSR3_MASK;
            break;
    }
}

//################
//#
//#    Interface publique
//#
//################

void Lance_Init(AM7990 *ptr) {
    lance = ptr;
    memset(lance, 0, sizeof(AM7990));
    am7990_reset();
    lance->acc = 0;
    lance_rebudget();
    fprintf(stderr, "Lance initialized\n");
}

void Lance_Reset(void) {
    am7990_reset();
    lance->acc = 0;
    lance_rebudget();
    fprintf(stderr, "Lance reset\n");
}

//
// CPU access (address relative to FFFE0000). The 7990 is a 16-bit device:
//   offset & 2 = 0: RDP, offset & 2 = 2: RAP
//   even byte -> D15-D8, odd byte -> D7-D0
//   long at 1800: RDP then RAP
// dataPtr[0] is the least significant byte of the value (Io_* convention).
//
void Lance_Write(BYTE *dataPtr, WORD addr, BYTE s) {
    lance_catch_up();                           // timers up to date before the command
    switch (s) {
        case 1: {
            WORD w = (addr & 1) ? dataPtr[0] : (WORD)(dataPtr[0] << 8);
            am7990_regs_w(addr & 2, w);
            break;
        }
        case 2:
            am7990_regs_w(addr & 2, (WORD)(dataPtr[0] | (dataPtr[1] << 8)));
            break;
        case 4:
            am7990_regs_w(addr & 2, (WORD)(dataPtr[2] | (dataPtr[3] << 8)));
            am7990_regs_w((addr + 2) & 2, (WORD)(dataPtr[0] | (dataPtr[1] << 8)));
            break;
    }
    // STRT / TDMD arm timer_poll, STOP turns everything off, a loopback transmit
    // may arm timer_send: new deadline.  A transmit to slirp may
    // also have put a reply (ARP...) in the receive queue.
    if (lance->timer_recv == 0) {
        Net_RxPump();
    }
    lance_rebudget();
}

void Lance_Read(BYTE *dataPtr, WORD addr, BYTE s) {
    WORD w;
    switch (s) {
        case 1:
            w = am7990_regs_r(addr & 2);
            dataPtr[0] = (addr & 1) ? (BYTE)w : (BYTE)(w >> 8);
            break;
        case 2:
            w = am7990_regs_r(addr & 2);
            dataPtr[0] = (BYTE)w;
            dataPtr[1] = (BYTE)(w >> 8);
            break;
        case 4:
            w = am7990_regs_r(addr & 2);
            dataPtr[2] = (BYTE)w;
            dataPtr[3] = (BYTE)(w >> 8);
            w = am7990_regs_r((addr + 2) & 2);
            dataPtr[0] = (BYTE)w;
            dataPtr[1] = (BYTE)(w >> 8);
            break;
    }
}

// emulation thread: a frame is being sent or received, or host frames wait for the
// receiver (turbo: not idle time, see system.c). The transmit ring poll (timer_poll) is
// always armed while TXON and does not count.
bool Lance_Busy(void) {
    return (lance->timer_send > 0) || (lance->timer_recv > 0) || (Net_RxQueued() > 0);
}

void Lance_DoTimers(void) {
    SDWORD cycles = lance->acc;                 // cycles elapsed since the last service
    lance->acc = 0;
    net_poll_timer -= cycles;
    if (net_poll_timer <= 0) {
        net_poll_timer = NET_POLL_PERIOD;
        Net_Poll();
    }
    if (lance->timer_send > 0) {
        lance->timer_send -= cycles;
        if (lance->timer_send <= 0) {
            lance->timer_send = 0;
#ifdef DEBUG_LANCE_TIMER
            fprintf(stderr, "LANCE send complete\n");
#endif
            am7990_send_complete_cb(lance->timer_send_result);
        }
    }
    if (lance->timer_recv > 0) {
        lance->timer_recv -= cycles;
        if (lance->timer_recv <= 0) {
            lance->timer_recv = 0;
#ifdef DEBUG_LANCE_TIMER
            fprintf(stderr, "LANCE recv complete\n");
#endif
            am7990_recv_complete_cb(lance->timer_recv_result);
        }
    }
    if (lance->timer_poll > 0) {
        lance->timer_poll -= cycles;
        if (lance->timer_poll <= 0) {
            lance->timer_poll = TX_POLL_PERIOD;
            am7990_transmit_poll();             // may reset timer_poll to 0
        }
    }
    if (lance->timer_recv == 0) {
        Net_RxPump();                           // host frames pending
    }
    lance_rebudget();
}

//
// Frame received from the wire, without FCS (phase 2: called by the network engine).
// Returns > 0 if the frame is taken, 0 if a receive is already in progress
// (the caller will retry), < 0 if it is ignored.
//
int Lance_Receive(const BYTE *frame, int len) {
    static BYTE buf[1518 + 4];
    if (lance->timer_recv > 0) return 0;
    lance_catch_up();                   // no effect from Net_RxPump (acc = 0)
    if ((lance->mode & MODE_LOOP) && (lance->mode & MODE_INTL)) return -1;
    if (len > 1514) len = 1514;
    memcpy(buf, frame, len);
    if (len < 60) {                 // minimum Ethernet padding
        memset(&buf[len], 0, 60 - len);
        len = 60;
    }
    DWORD const crc = (DWORD)crc32(0, buf, len);
    buf[len++] = (BYTE)(crc >> 0);
    buf[len++] = (BYTE)(crc >> 8);
    buf[len++] = (BYTE)(crc >> 16);
    buf[len++] = (BYTE)(crc >> 24);

    int result = am7990_receive(buf, len);
    if (result == -1) return -1;
    lance->timer_recv = byte_cycles(len + 8);
    lance->timer_recv_result = result;
    lance_rebudget();                   // new deadline: end of receive
    return len;
}

// s94: snapshot (the rest of the state is in the AM7990 structure)
void Lance_Snapshot(SNAP *s) {
    Snapshot_Data(s, "LANCE", &net_poll_timer, sizeof(net_poll_timer));
}
