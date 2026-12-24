//
//  io.h
//  Mvme147
//
//  Created by Olivier De Smet on 21/10/2026. & Claude
//

#ifndef IO_H
#define IO_H

#include "types.h"

#include "vmechip.h"

#include "scsi.h"

#include "lance.h"

typedef enum INT_SOURCE {
    // PCC
    IO_INT_NONE = 0,
    IO_INT_ACFAIL,      // level 7    vector xxxx0000
    IO_INT_BERR,        // level 7    vector xxxx0001
    IO_INT_ABORT,       // level 7    vector xxxx0010
    IO_INT_SERIAL,    // PCC level prog vector xxxx0011 or Z83C50 level ?    vector ??? see bit intext in serial_prt_int_ctrl
    IO_INT_LANCE,       // level prog vector xxxx0100
    IO_INT_SCSI,        // level prog vector xxxx0101
    IO_INT_SCSI_DMA,    // level prog vector xxxx0110
    IO_INT_PRINTER,     // level prog vector xxxx0111
    IO_INT_TIMER1,      // level prog vector xxxx1000
    IO_INT_TIMER2,      // level prog vector xxxx1001
    IO_SOFT_1,          // level prog vector xxxx1010
    IO_SOFT_2,          // level prog vector xxxx1011
    // VME
    IO_INT_WPBERR,      // level 7    vector yyyyy111
    IO_INT_SYSFAIL,     // level 6    vector yyyyy110
    IO_INT_SIGHP,       // level 5    vector yyyyy101
    IO_INT_LM1,         // level 4    vector yyyyy100
    IO_INT_IACK,        // level 3    vector yyyyy011
    IO_INT_LM0,         // level 2    vector yyyyy010
    IO_INT_SIGLP,       // level 1    vector yyyyy001
    IO_VME_IRQ7,        // level 7    vector from slave
    IO_VME_IRQ6,        // level 6    vector from slave
    IO_VME_IRQ5,        // level 5    vector from slave
    IO_VME_IRQ4,        // level 4    vector from slave
    IO_VME_IRQ3,        // level 3    vector from slave
    IO_VME_IRQ2,        // level 2    vector from slave
    IO_VME_IRQ1,        // level 1    vector from slave
} INT_SOURCE;

typedef struct {
    BYTE        bram[0x1000];       // from FFFE0000 to FFFE0FFF
    BYTE        clk_seconds;
    BYTE        clk_minutes;
    BYTE        clk_hours;
    BYTE        clk_day;
    BYTE        clk_date;
    BYTE        clk_month;
    BYTE        clk_year;
    uint64_t    clk_last;
    bool        clk_stop;
    bool        clk_update;
    bool        clk_write;
    bool        clk_ft;
    
    PCC         Pcc;                // from FFFE1000 to FFFE101F and repeat up to FFFE17FF
    AM7990      Lance;              // from FFFE1800 to FFFE1803 and repeat up to FFFE1FFF
    VME         Vme;                // from FFFE2000 to FFFE201F and repeat up to FFFE27FF
    union {
        BYTE B;
        struct {
            BYTE    stat12      : 1;    // 12V status for printer & ethernet -> 1
            BYTE    low         : 1;    // always 0
            BYTE                : 1;
            BYTE    busy        : 1;    // printer busy
            BYTE    pe          : 1;    // paper empty
            BYTE    select      : 1;    // printer selected
            BYTE    fault       : 1;    // printer fault
            BYTE    ack         : 1;    // printer ack
        };
    } Prt_status;                   // at   FFFE2800             and repeat up to FFFE2FFF
    BYTE        Prt_data;
    SERIAL      Serial1;         // from FFFE3000 to FFFE3001 and repeat up to FFFE37FF     // channel B
                                 // from FFFE3002 to FFFE3003 and repeat up to FFFE37FF     // channel A
    SERIAL      Serial2;         // from FFFE3800 to FFFE3801 and repeat up to FFFE3FFF     // channel B
                                 // from FFFE3802 to FFFE3803 and repeat up to FFFE3FFF     // channel A
    BYTE        Serials_vector;
    uint64_t    Serials_next;       // System.cycles of the next serial event (Serials_Do); 0 = at once
    // s88 (B1): single device deadline. The emulation loop only tests System.cycles >=
    // next_event after each instruction; the devices are brought up to date lazily
    // (Io_Sync) before any register access and served by Io_Service at the deadline.
    // Rule: next_event must never be later than the earliest device event (setting it
    // lower, e.g. 0, is always safe: Io_Service is a no-op for a device that is not due).
    uint64_t    next_event;         // System.cycles of the next device event
    uint64_t    synced;             // System.cycles up to which PCC and LANCE time is counted
    SCSI        Scsi;               // from FFFE4000 to FFFE401F and repeat up to FFFE4FFF
        
    BYTE        ScsiLun[8];       // device on bus lun

    BYTE        serial_int_level;       // done globally by Z83C30 if needed ...
    BYTE        serial_int_vector;

    bool int_level[27];
    bool int_prev_level[27];
    bool int_enable[27];
    BYTE int_vector[27];
    BYTE int_il[27];

    // pending level and vector: in the CPU (CPU_IRQ, cpu30.h), set by Io_Interrupt()
    INT_SOURCE irq_src;         // selected source

    int tcycles;
} IO;

BYTE Io_Interrupt(void);        // level on the interrupt input of the CPU (CPU0->Cpu.irq updated)
// s89: something changed in the sources, masks, levels or vectors: the CPU looks at its
// interrupt input before the next instruction
#define Io_IrqChanged()     ((void)(CPU0->Cpu.irq.changed = true))
void Io_Int(INT_SOURCE inte, bool level);
void Io_Reset(void);            // board RESET: PCC, VMEchip, SCC put back into their power-up state

void Io_raj_Vect_Base(void);

void Io_Init(IO *ptr);
void Io_Patch(void);

void Io_Clock_Sync(void);

void Io_Write(BYTE *dataPtr, WORD addr, BYTE s);
void Io_Read(BYTE *dataPtr, WORD addr, BYTE s);

// s88 (B1): device time (see next_event)
void Io_Sync(void);             // count the PCC / LANCE time up to System.cycles (no event can be due)
void Io_Reschedule(void);       // recompute next_event from the device states (after Io_Sync)
void Io_Service(void);          // System.cycles >= next_event: serve the devices that are due

void Io_Write_Short(BYTE *dataPtr, WORD addr, BYTE s);
void Io_Read_Short(BYTE *dataPtr, WORD addr, BYTE s);

#endif
