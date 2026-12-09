//
//  vmechip.h
//  Mmve147
//
//  Created by Olivier De Smet on 21/09/2026. & Claude
//

#ifndef VMECHIP_H
#define VMECHIP_H

#include "types.h"

// #define DEBUG_VMECHIP                        // VMEchip register accesses on stderr
#ifdef DEBUG_VMECHIP
#define VME_DBG(...)    fprintf(stderr, __VA_ARGS__)
#else
#define VME_DBG(...)    do { if (0) fprintf(stderr, __VA_ARGS__); } while (0)   // still type-checked, no code
#endif

typedef struct {    // VME chip regs at FFFE2001
    BYTE    : 8;
    union {
        BYTE    b;
        struct {
            BYTE scon       : 1;
            BYTE sreset     : 1;
            BYTE brdfail    : 1;
            BYTE robin      : 1;
            BYTE            : 4;
        };
    } sys_ctrl_cfg;
    BYTE    : 8;
    union {
        BYTE    b;
        struct {
            BYTE rqlev      : 2;
            BYTE            : 1;
            BYTE rnever     : 1;
            BYTE rwd        : 1;
            BYTE ronr       : 1;
            BYTE dhb        : 1;
            BYTE dwb        : 1;
        };
    } vmeb_req_cfg;
    BYTE    : 8;
    union {
        BYTE    b;
        struct {
            BYTE masd16     : 1;
            BYTE masa24     : 1;
            BYTE masa16     : 1;
            BYTE masuat     : 1;
            BYTE cfill      : 1;
            BYTE maswp      : 1;
            BYTE _020       : 1;
            BYTE ddtack     : 1;
        };
    } master_cfg;
    BYTE    : 8;
    union {
        BYTE    b;
        struct {
            BYTE slvd16     : 1;
            BYTE            : 4;
            BYTE slvwp      : 1;
            BYTE            : 1;
            BYTE slven      : 1;
        };
    } slave_cfg;
    BYTE    : 8;
    union {
        BYTE    b;
        struct {
            BYTE lbto       : 2;
            BYTE acto       : 2;
            BYTE vbto       : 2;
            BYTE arbto      : 1;
            BYTE            : 1;
        };
    } timer_cfg;
    BYTE    : 8;
    union {
        BYTE    b;
        struct {
            BYTE data       : 1;
            BYTE prgm       : 1;
            BYTE block      : 1;
            BYTE shrt       : 1;
            BYTE stnd       : 1;
            BYTE exted      : 1;
            BYTE user       : 1;
            BYTE sper       : 1;
        };
    } slave_addr_mod;
    BYTE    : 8;
    union {
        BYTE    b;
        struct {
            BYTE am         : 6;
            BYTE            : 1;
            BYTE amsel      : 1;
        };
    } master_addr_mod;
    BYTE    : 8;
    union {
        BYTE    b;
        struct {
            BYTE            : 1;
            BYTE ien        : 7;
        };
    } int_hand_mask;
    BYTE    : 8;
    union {
        BYTE    b;
        struct {
            BYTE            : 1;
            BYTE siglen     : 1;
            BYTE lm0en      : 1;
            BYTE iacken     : 1;
            BYTE lm1en      : 1;
            BYTE sighen     : 1;
            BYTE sfien      : 1;
            BYTE wperren    : 1;
        };
    } utl_int_mask;
    BYTE    : 8;
    union {
        BYTE    b;
        struct {
            BYTE uid        : 3;
            BYTE uvb        : 5;
        };
    } utl_int_vect;
    BYTE    : 8;
    union {
        BYTE    b;
        struct {
            BYTE il         : 3;
            BYTE            : 5;
        };
    } int_req;
    BYTE    : 8;
    union {
        BYTE    b;
        struct {
            BYTE d0         : 8;
        };
    } vmeb_stat_id;
    BYTE    : 8;
    union {
        BYTE    b;
        struct {
            BYTE lbto       : 1;
            BYTE acto       : 1;
            BYTE vberr      : 1;
            BYTE rmcerr     : 1;
            BYTE            : 4;
        };
    } bus_err_stat;
    BYTE    : 8;
    union {
        BYTE    b;
        struct {
            BYTE gcsra      : 4;
            BYTE            : 4;
        };
    } gcsr_base_addr;
    BYTE    : 8;
    BYTE    : 8;
    BYTE    : 8;
    BYTE    : 8;
// VMEchip Global Control and Status Register
    BYTE    : 8;
    union {
        BYTE    b;
        struct {
            BYTE chipid     : 4;
            BYTE lm         : 4;
        };
    } global0;
    BYTE    : 8;
    union {
        BYTE    b;
        struct {
            BYTE siglp      : 1;
            BYTE sighp      : 1;
            BYTE            : 2;
            BYTE brdfail    : 1;
            BYTE isf        : 1;
            BYTE scon       : 1;
            BYTE r_h        : 1;
        };
    } global1;
    BYTE    : 8;
    union {
        BYTE    b;
    } brdid;
    BYTE    : 8;
    union {
        BYTE    b;
    } gpcsr0;
    BYTE    : 8;
    union {
        BYTE    b;
    } gpcsr1;
    BYTE    : 8;
    union {
        BYTE    b;
    } gpcsr2;
    BYTE    : 8;
    union {
        BYTE    b;
    } gpcsr3;
    BYTE    : 8;
    union {
        BYTE    b;
    } gpcsr4;
} VME_REGS;

typedef struct {
    VME_REGS    r;
    BYTE        slave_vect;
} VME;

void VmeChip_Init(VME *ptr);
void VmeRajSlaveVect(void);

void VmeChip_Write(WORD reg, BYTE data);
BYTE VmeChip_Read(WORD reg);
BYTE VmeChip_Peek(WORD reg);                // debugger: register value, no side effect

#endif
