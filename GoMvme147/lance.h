//
//  lance.h
//  Mvme147
//
//  Created by Olivier De Smet on 22/11/2026. & Claude
//
//  AMD Am7990 LANCE (MVME147: registers at FFFE1800 RDP / FFFE1802 RAP,
//  repeated up to FFFE1FFF, interrupt via PCC 0x28, vector base|4)
//

#ifndef lance_h
#define lance_h

#include "types.h"

// CSR0 bits
#define CSR0_INIT 0x0001 // initialize
#define CSR0_STRT 0x0002 // start
#define CSR0_STOP 0x0004 // stop
#define CSR0_TDMD 0x0008 // transmit demand
#define CSR0_TXON 0x0010 // transmitter on
#define CSR0_RXON 0x0020 // receiver on
#define CSR0_INEA 0x0040 // interrupt enable
#define CSR0_INTR 0x0080 // interrupt flag
#define CSR0_IDON 0x0100 // initialization done
#define CSR0_TINT 0x0200 // transmitter interrupt
#define CSR0_RINT 0x0400 // receiver interrupt
#define CSR0_MERR 0x0800 // memory error
#define CSR0_MISS 0x1000 // missed packet
#define CSR0_CERR 0x2000 // collision error
#define CSR0_BABL 0x4000 // babble
#define CSR0_ERR  0x8000 // error

// CSR3 bits
#define CSR3_BCON 0x0001 // byte control
#define CSR3_ACON 0x0002 // ale control
#define CSR3_BSWP 0x0004 // byte swap
#define CSR3_MASK 0x0007

// MODE register (initialisation block)
#define MODE_DRX  0x0001 // disable the receiver
#define MODE_DTX  0x0002 // disable the transmitter
#define MODE_LOOP 0x0004 // loopback
#define MODE_DTCR 0x0008 // disable transmit crc
#define MODE_COLL 0x0010 // force collision
#define MODE_DRTY 0x0020 // disable retry
#define MODE_INTL 0x0040 // internal loopback
#define MODE_EMBA 0x0080 // C-LANCE only
#define MODE_PROM 0x8000 // promiscuous

//
// No bit fields: with 'unsigned' the compiler allocates 4 bytes per
// struct and the old csr[]/csr0/csr3 union did not overlap.
//
typedef struct {
    WORD    rap;                // CSR index (0 to 3)
    WORD    csr[4];

    // initialisation block
    WORD    mode;
    BYTE    physical_addr[6];
    QWORD   logical_addr_filter;
    bool    idon;

    DWORD   rx_ring_base;
    DWORD   tx_ring_base;
    BYTE    rx_ring_mask;       // (length - 1)
    BYTE    tx_ring_mask;
    BYTE    rx_ring_pos;
    BYTE    tx_ring_pos;
    WORD    rx_md[4];
    WORD    tx_md[4];

    // loopback buffer
    BYTE    lb_buf[40];
    WORD    lb_length;

    // timeouts, in CPU cycles (0 = inactive)
    SDWORD  timer_poll;
    SDWORD  timer_send;
    int     timer_send_result;
    SDWORD  timer_recv;
    int     timer_recv_result;

    // deferred service (step 1): Io_Sync() / Io_Service() accumulate cycles in acc;
    // Io_Service() only calls Lance_DoTimers() when acc >= budget, budget being the
    // nearest deadline (timers above and host network poll)
    SDWORD  acc;
    SDWORD  budget;

    bool    dma_error;          // DMA access outside memory during the current operation
    bool    intr_out_state;     // state of the INTR line to the PCC

    // statistics / host side (phase 2)
    DWORD   tx_frames;
    DWORD   rx_frames;
    bool    promisc;
    BYTE    mac[6];
} AM7990;

void Lance_Init(AM7990 *ptr);       // to be called once (Io_Init)
void Lance_Reset(void);             // hardware reset

// same convention as Io_Write/Io_Read: dataPtr[0] = least significant byte
void Lance_Write(BYTE *dataPtr, WORD addr, BYTE s);
void Lance_Read(BYTE *dataPtr, WORD addr, BYTE s);

bool Lance_Busy(void);              // frame in progress or host frames queued (turbo)
void Lance_DoTimers(void);          // when acc >= budget (Io_Service)

// receive a frame coming from the "wire" (without FCS): phase 2
int  Lance_Receive(const BYTE *buf, int len);

#endif /* lance_h */
